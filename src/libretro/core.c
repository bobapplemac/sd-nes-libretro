#include <libretro.h>

#include "audio.h"
#include "board.h"
#include "palette.h"
#include "persune_palettes.h"
#include "state.h"

#include <stdlib.h>
#include <string.h>

enum {
    WIDTH = 256,
    HEIGHT = 240,
    PIXELS = WIDTH * HEIGHT,
    FULL_FRAME_TRANSITIONS = 341 * 262 * PPU_TRANSITIONS_PER_DOT,
    AUDIO_FRAME_CAPACITY = 1024
};

typedef struct {
    SdnesCartridge *cartridge;
    SdnesState state;
    uint64_t rom_fingerprint;
    enum retro_pixel_format format;
    union {
        uint32_t xrgb[PIXELS];
        uint16_t rgb16[PIXELS];
    } video;
    int16_t pcm[AUDIO_FRAME_CAPACITY * 2];
    bool faulted;
} Game;

static Game *game;
static bool initialized;
static bool joypad_connected[2] = {true, true};
static uint32_t sdnes_colors[SDNES_PALETTE_CODES * SDNES_EMPHASIS_BANKS];
static const uint32_t *colors = persune_2c02g_us;
static retro_environment_t environment;
static retro_video_refresh_t video_refresh;
static retro_audio_sample_t audio_sample;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;
static retro_log_printf_t log_message;

static const unsigned int nes_button_ids[] = {
    RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B,
    RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START,
    RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN,
    RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT
};

void retro_set_environment(retro_environment_t callback)
{
    // This single option also works with hosts using the original option API.
    static struct retro_variable options[] = {
        {"sdnes_palette", "Color palette; Persune 2C02G (US)|SD-NES|Persune GV-USB2 (NTSC-M)"},
        {NULL, NULL}
    };
    environment = callback;
    if (environment != NULL)
        environment(RETRO_ENVIRONMENT_SET_VARIABLES, options);
}
void retro_set_video_refresh(retro_video_refresh_t callback) { video_refresh = callback; }
void retro_set_audio_sample(retro_audio_sample_t callback) { audio_sample = callback; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t callback) { audio_batch = callback; }
void retro_set_input_poll(retro_input_poll_t callback) { input_poll = callback; }
void retro_set_input_state(retro_input_state_t callback) { input_state = callback; }

unsigned int retro_api_version(void) { return RETRO_API_VERSION; }

void retro_init(void)
{
    if (initialized)
        return;
    initialized = true;
    sdnes_palette_init(sdnes_colors);
    struct retro_log_callback logging = {0};
    if (environment != NULL && environment(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging))
        log_message = logging.log;
}

void retro_get_system_info(struct retro_system_info *info)
{
    *info = (struct retro_system_info){
        .library_name = "SD-NES-Libretro",
        .library_version = SDNES_VERSION,
        .valid_extensions = "nes",
        .need_fullpath = false,
        .block_extract = false
    };
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
    /* NTSC nominal rate averages the full and shortened rendered frames. */
    double master_rate = (double)SDNES_MASTER_TRANSITIONS_NUMERATOR /
                         (double)SDNES_MASTER_TRANSITIONS_DENOMINATOR;
    *info = (struct retro_system_av_info){
        .geometry = {
            .base_width = WIDTH, .base_height = HEIGHT, .max_width = WIDTH, .max_height = HEIGHT,
            .aspect_ratio = 4.0f / 3.0f
        },
        .timing = {.fps = master_rate / (FULL_FRAME_TRANSITIONS - 4), .sample_rate = (double)SDNES_SAMPLE_RATE}
    };
}

void retro_set_controller_port_device(unsigned int port, unsigned int device)
{
    if (port >= 2)
        return;
    joypad_connected[port] = device == RETRO_DEVICE_JOYPAD;
    if (game != NULL)
        game->state.board.controller_connected[port] = joypad_connected[port];
}

static enum retro_pixel_format negotiate_pixel_format(void)
{
    if (environment == NULL)
        return RETRO_PIXEL_FORMAT_0RGB1555;
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    if (environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
        return format;
    format = RETRO_PIXEL_FORMAT_RGB565;
    if (environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
        return format;
    /* Libretro defaults to 0RGB1555 in the absence of negotiation. */
    format = RETRO_PIXEL_FORMAT_0RGB1555;
    environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format);
    return format;
}

static void describe_inputs(void)
{
    if (environment == NULL)
        return;
    static const char *const labels[] = {"A", "B", "Select", "Start", "Up", "Down", "Left", "Right"};
    static struct retro_input_descriptor descriptors[17];
    for (unsigned int port = 0; port < 2; ++port) {
        for (unsigned int button = 0; button < 8; ++button) {
            descriptors[port * 8u + button] = (struct retro_input_descriptor){
                .port = port, .device = RETRO_DEVICE_JOYPAD, .index = 0,
                .id = nes_button_ids[button], .description = labels[button]
            };
        }
    }
    environment(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors);
}

static void select_palette(void)
{
    struct retro_variable option = {.key = "sdnes_palette"};
    colors = persune_2c02g_us;
    if (environment == NULL || !environment(RETRO_ENVIRONMENT_GET_VARIABLE, &option) || option.value == NULL)
        return;
    if (strcmp(option.value, "SD-NES") == 0)
        colors = sdnes_colors;
    else if (strcmp(option.value, "Persune GV-USB2 (NTSC-M)") == 0)
        colors = persune_gvusb2;
}

bool retro_load_game(const struct retro_game_info *info)
{
    if (!initialized || game != NULL || info == NULL)
        return false;
    SdnesCartridge *cartridge;
    SdnesCartridgeResult result = sdnes_cartridge_load(info->data, info->size, &cartridge);
    if (result != SDNES_CARTRIDGE_OK) {
        if (log_message != NULL)
            log_message(RETRO_LOG_ERROR, "SD-NES could not load the cartridge (result %d).\n", (int)result);
        return false;
    }
    Game *loaded = calloc(1, sizeof *loaded);
    if (loaded == NULL || !sdnes_board_power(&loaded->state.board, cartridge, 0, true)) {
        sdnes_cartridge_free(cartridge);
        free(loaded);
        return false;
    }
    loaded->cartridge = cartridge;
    loaded->rom_fingerprint = sdnes_state_fingerprint(info->data, info->size);
    loaded->format = negotiate_pixel_format();
    for (unsigned int port = 0; port < 2; ++port)
        loaded->state.board.controller_connected[port] = joypad_connected[port];
    loaded->state.levels = sdnes_apu_levels(&loaded->state.board.cpu.apu);
    sdnes_audio_power(&loaded->state.audio, loaded->state.levels);
    game = loaded;
    select_palette();
    describe_inputs();
    return true;
}

void retro_unload_game(void)
{
    if (game != NULL) {
        sdnes_cartridge_free(game->cartridge);
        free(game);
        game = NULL;
    }
}

void retro_deinit(void)
{
    retro_unload_game();
    initialized = false;
    joypad_connected[0] = true;
    joypad_connected[1] = true;
    log_message = NULL;
}

void retro_reset(void)
{
    if (game != NULL)
        sdnes_reset_request(&game->state.board.reset);
}

static void sample_inputs(SdnesBoard *board)
{
    if (input_poll != NULL)
        input_poll();
    for (unsigned int port = 0; port < 2; ++port) {
        uint8_t buttons = 0;
        if (input_state != NULL && board->controller_connected[port]) {
            for (unsigned int button = 0; button < 8; ++button) {
                if (input_state(port, RETRO_DEVICE_JOYPAD, 0, nes_button_ids[button]) != 0)
                    buttons |= (uint8_t)(1u << button);
            }
        }
        /* These inputs are held for the complete run call. The emulated
           hardware still determines when OUT0 latches them. */
        board->controllers[port].buttons = buttons;
    }
}

static void store_pixel(Game *loaded, SdnesPixel pixel)
{
    unsigned int index = pixel.y * WIDTH + pixel.x;
    uint32_t rgb = colors[pixel.emphasis * SDNES_PALETTE_CODES + pixel.color];
    if (loaded->format == RETRO_PIXEL_FORMAT_XRGB8888) {
        loaded->video.xrgb[index] = rgb & UINT32_C(0xffffff);
    } else {
        uint32_t red = (rgb >> 19) & 0x1fu;
        uint32_t blue = (rgb >> 3) & 0x1fu;
        if (loaded->format == RETRO_PIXEL_FORMAT_RGB565) {
            uint32_t green = (rgb >> 10) & 0x3fu;
            loaded->video.rgb16[index] = (uint16_t)((red << 11) | (green << 5) | blue);
        } else {
            uint32_t green = (rgb >> 11) & 0x1fu;
            loaded->video.rgb16[index] = (uint16_t)((red << 10) | (green << 5) | blue);
        }
    }
}

static size_t run_frame(Game *loaded)
{
    SdnesBoard *board = &loaded->state.board;
    size_t samples = 0;
    uint64_t start = board->master_transition;
    while (board->master_transition - start < FULL_FRAME_TRANSITIONS + 64u) {
        if (!sdnes_board_advance(board, sdnes_board_next_action(board)))
            break;
        if (board->cpu.cycle_boundary)
            loaded->state.levels = sdnes_apu_levels(&board->cpu.apu);
        if (board->master_transition >= loaded->state.audio.sample_floor || board->cpu.cycle_boundary) {
            int16_t sample;
            if (sdnes_audio_advance(&loaded->state.audio, board->master_transition, loaded->state.levels, &sample)) {
                if (samples >= AUDIO_FRAME_CAPACITY)
                    break;
                loaded->pcm[samples * 2u] = sample;
                loaded->pcm[samples * 2u + 1u] = sample;
                ++samples;
            }
        }
        if (!board->reset.released) {
            loaded->state.frame_started = false;
        } else if (board->ppu.dot_boundary) {
            if (board->ppu.pixel_valid)
                store_pixel(loaded, board->ppu.pixel);
            if (board->ppu.scanline == 0 && board->ppu.dot == 0) {
                if (loaded->state.frame_started)
                    return samples;
                loaded->state.frame_started = true;
            }
        }
    }
    loaded->faulted = true;
    if (log_message != NULL)
        log_message(RETRO_LOG_ERROR, "SD-NES stopped at transition %llu (fault %d, address $%04x).\n",
                    (unsigned long long)board->master_transition, (int)board->fault.kind,
                    (unsigned int)board->fault.address);
    return samples;
}

void retro_run(void)
{
    if (game == NULL)
        return;
    bool palette_changed = false;
    if (environment != NULL && environment(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &palette_changed) && palette_changed)
        select_palette();
    sample_inputs(&game->state.board);
    size_t samples = game->faulted ? 0 : run_frame(game);
    if (video_refresh != NULL) {
        if (game->format == RETRO_PIXEL_FORMAT_XRGB8888)
            video_refresh(game->video.xrgb, WIDTH, HEIGHT, WIDTH * sizeof(uint32_t));
        else
            video_refresh(game->video.rgb16, WIDTH, HEIGHT, WIDTH * sizeof(uint16_t));
    }
    if (samples != 0 && audio_batch != NULL) {
        /* The frontend controls backpressure. Keep the emulated sample grid
           advancing if it accepts only part of a batch. */
        audio_batch(game->pcm, samples);
    } else if (audio_sample != NULL) {
        for (size_t i = 0; i < samples; ++i)
            audio_sample(game->pcm[2u * i], game->pcm[2u * i + 1u]);
    }
}

unsigned int retro_get_region(void) { return RETRO_REGION_NTSC; }
size_t retro_serialize_size(void)
{
    return game == NULL ? 0 : SDNES_STATE_SIZE;
}

bool retro_serialize(void *data, size_t size)
{
    return game != NULL && !game->faulted &&
           sdnes_state_write(&game->state, game->rom_fingerprint, data, size);
}

bool retro_unserialize(const void *data, size_t size)
{
    if (game == NULL || !sdnes_state_read(&game->state, game->rom_fingerprint, data, size))
        return false;
    game->faulted = false;
    /* Normal runs replace the full frame. A previous fault frame is stale. */
    memset(&game->video, 0, sizeof game->video);
    return true;
}
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned int index, bool enabled, const char *code)
{
    (void)index;
    (void)enabled;
    (void)code;
}
bool retro_load_game_special(unsigned int type, const struct retro_game_info *info, size_t count)
{
    (void)type;
    (void)info;
    (void)count;
    return false;
}

void *retro_get_memory_data(unsigned int id)
{
    if (game == NULL)
        return NULL;
    if (id == RETRO_MEMORY_SYSTEM_RAM)
        return game->state.board.wram.bytes;
    size_t size;
    return id == RETRO_MEMORY_SAVE_RAM ? sdnes_board_save_ram(&game->state.board, &size) : NULL;
}

size_t retro_get_memory_size(unsigned int id)
{
    if (game == NULL)
        return 0;
    if (id == RETRO_MEMORY_SYSTEM_RAM)
        return SDNES_RAM_CAPACITY;
    size_t size = 0;
    if (id == RETRO_MEMORY_SAVE_RAM)
        sdnes_board_save_ram(&game->state.board, &size);
    return size;
}
