#define RETRO_IMPORT_SYMBOLS
#include <libretro.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
typedef HMODULE Library;
typedef FARPROC Symbol;

static Library open_library(const char *path) { return LoadLibraryA(path); }
static Symbol find_symbol(Library module, const char *name) { return GetProcAddress(module, name); }
static void close_library(Library module) { FreeLibrary(module); }
#else
#include <dlfcn.h>
typedef void *Library;
typedef void *Symbol;

static Library open_library(const char *path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); }
static Symbol find_symbol(Library module, const char *name) { return dlsym(module, name); }
static void close_library(Library module) { dlclose(module); }
#endif

typedef struct {
    void (RETRO_CALLCONV *retro_set_environment)(retro_environment_t);
    void (RETRO_CALLCONV *retro_set_video_refresh)(retro_video_refresh_t);
    void (RETRO_CALLCONV *retro_set_audio_sample)(retro_audio_sample_t);
    void (RETRO_CALLCONV *retro_set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (RETRO_CALLCONV *retro_set_input_poll)(retro_input_poll_t);
    void (RETRO_CALLCONV *retro_set_input_state)(retro_input_state_t);
    void (RETRO_CALLCONV *retro_init)(void);
    void (RETRO_CALLCONV *retro_deinit)(void);
    unsigned int (RETRO_CALLCONV *retro_api_version)(void);
    void (RETRO_CALLCONV *retro_get_system_info)(struct retro_system_info *);
    void (RETRO_CALLCONV *retro_get_system_av_info)(struct retro_system_av_info *);
    void (RETRO_CALLCONV *retro_set_controller_port_device)(unsigned int, unsigned int);
    void (RETRO_CALLCONV *retro_reset)(void);
    void (RETRO_CALLCONV *retro_run)(void);
    size_t (RETRO_CALLCONV *retro_serialize_size)(void);
    bool (RETRO_CALLCONV *retro_serialize)(void *, size_t);
    bool (RETRO_CALLCONV *retro_unserialize)(const void *, size_t);
    void (RETRO_CALLCONV *retro_cheat_reset)(void);
    void (RETRO_CALLCONV *retro_cheat_set)(unsigned int, bool, const char *);
    bool (RETRO_CALLCONV *retro_load_game)(const struct retro_game_info *);
    bool (RETRO_CALLCONV *retro_load_game_special)(unsigned int, const struct retro_game_info *, size_t);
    void (RETRO_CALLCONV *retro_unload_game)(void);
    unsigned int (RETRO_CALLCONV *retro_get_region)(void);
    void *(RETRO_CALLCONV *retro_get_memory_data)(unsigned int);
    size_t (RETRO_CALLCONV *retro_get_memory_size)(unsigned int);
} Api;

static void check(bool pass, const char *description)
{
    if (!pass) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static void load_symbol(Library module, const char *name, void *destination, size_t size)
{
    Symbol symbol = find_symbol(module, name);
    if (symbol == NULL || size != sizeof symbol) {
        fprintf(stderr, "Missing or incompatible ABI symbol %s\n", name);
        exit(EXIT_FAILURE);
    }
    memcpy(destination, &symbol, size);
}

static Api load_api(Library module)
{
    Api api;
#define LOAD(name) load_symbol(module, #name, &api.name, sizeof api.name)
    LOAD(retro_set_environment);
    LOAD(retro_set_video_refresh);
    LOAD(retro_set_audio_sample);
    LOAD(retro_set_audio_sample_batch);
    LOAD(retro_set_input_poll);
    LOAD(retro_set_input_state);
    LOAD(retro_init);
    LOAD(retro_deinit);
    LOAD(retro_api_version);
    LOAD(retro_get_system_info);
    LOAD(retro_get_system_av_info);
    LOAD(retro_set_controller_port_device);
    LOAD(retro_reset);
    LOAD(retro_run);
    LOAD(retro_serialize_size);
    LOAD(retro_serialize);
    LOAD(retro_unserialize);
    LOAD(retro_cheat_reset);
    LOAD(retro_cheat_set);
    LOAD(retro_load_game);
    LOAD(retro_load_game_special);
    LOAD(retro_unload_game);
    LOAD(retro_get_region);
    LOAD(retro_get_memory_data);
    LOAD(retro_get_memory_size);
#undef LOAD
    return api;
}

static enum retro_pixel_format accepted_format;
static unsigned int offered_formats;
static unsigned int descriptor_count;
static bool polled;
static bool a_pressed[2];
static unsigned int reads[2];
static unsigned int videos;
static unsigned int batches;
static unsigned int sample_calls;
static uint64_t samples;
static uint64_t pcm_fingerprint;
static bool palette_registered;
static const char *palette_value;
static bool palette_changed;
static uint32_t expected_rgb = 0x575757;
static bool replaying;
static uint64_t video_fingerprint;

static bool RETRO_CALLCONV environment(unsigned int command, void *data)
{
    if (command == RETRO_ENVIRONMENT_SET_VARIABLES) {
        const struct retro_variable *options = data;
        check(strcmp(options[0].key, "sdnes_palette") == 0 &&
              strcmp(options[0].value, "Color palette; Persune 2C02G (US)|SD-NES|Persune GV-USB2 (NTSC-M)") == 0 &&
              options[1].key == NULL && options[1].value == NULL,
              "Palette registration puts Persune 2C02G (US) first as the default");
        palette_registered = true;
        return true;
    }
    if (command == RETRO_ENVIRONMENT_GET_VARIABLE && palette_value != NULL) {
        struct retro_variable *option = data;
        check(strcmp(option->key, "sdnes_palette") == 0, "Core queries the advertised palette key");
        option->value = palette_value;
        palette_changed = false;
        return true;
    }
    if (command == RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE && palette_value != NULL) {
        *(bool *)data = palette_changed;
        return true;
    }
    if (command == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT) {
        ++offered_formats;
        return *(const enum retro_pixel_format *)data == accepted_format;
    }
    if (command == RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS) {
        const struct retro_input_descriptor *descriptors = data;
        descriptor_count = 0;
        while (descriptors[descriptor_count].description != NULL) {
            check(descriptor_count < 16, "Too many input descriptors");
            check(descriptors[descriptor_count].port < 2 &&
                  descriptors[descriptor_count].device == RETRO_DEVICE_JOYPAD,
                  "Descriptors advertise standard joypads on ports 0 and 1");
            ++descriptor_count;
        }
        return true;
    }
    return false;
}

static void RETRO_CALLCONV poll_input(void)
{
    check(!polled, "retro_run must poll each input snapshot only once");
    polled = true;
}

static int16_t RETRO_CALLCONV get_input(unsigned int port, unsigned int device, unsigned int index,
                                        unsigned int button)
{
    check(polled && port < 2 && device == RETRO_DEVICE_JOYPAD && index == 0,
          "Core reads joypads after polling");
    ++reads[port];
    return button == RETRO_DEVICE_ID_JOYPAD_A && a_pressed[port] ? 1 : 0;
}

static void RETRO_CALLCONV video(const void *data, unsigned int width, unsigned int height, size_t pitch)
{
    check(polled && data != NULL && width == 256 && height == 240, "Complete software frame");
    if (replaying) {
        check(pitch == 1024, "Save-state replay receives XRGB8888");
        const uint32_t *pixels = data;
        for (size_t i = 0; i < (size_t)width * height; ++i)
            video_fingerprint = (video_fingerprint ^ pixels[i]) * UINT64_C(1099511628211);
    } else if (accepted_format == RETRO_PIXEL_FORMAT_XRGB8888) {
        const uint32_t *pixels = data;
        check(pitch == 1024 && pixels[0] == expected_rgb && pixels[256 * 240 - 1] == expected_rgb,
              "XRGB8888 pixel packing, width, and pitch");
    } else {
        const uint16_t *pixels = data;
        uint16_t expected = accepted_format == RETRO_PIXEL_FORMAT_RGB565 ? 0x52aa : 0x294a;
        check(pitch == 512 && pixels[0] == expected && pixels[256 * 240 - 1] == expected,
              "16-bit software pixel packing, width, and pitch");
    }
    ++videos;
}

static void add_sample(int16_t left, int16_t right)
{
    check(left == right, "NES mono signal is duplicated into interleaved stereo");
    ++samples;
    pcm_fingerprint = (pcm_fingerprint ^ (uint16_t)left) * UINT64_C(1099511628211);
}

static size_t RETRO_CALLCONV batch_audio(const int16_t *pcm, size_t frames)
{
    check(frames >= 798 && frames <= 800, "Audio batch has one frame's worth of PCM");
    ++batches;
    for (size_t index = 0; index < frames; ++index)
        add_sample(pcm[2u * index], pcm[2u * index + 1u]);
    return frames;
}

static void RETRO_CALLCONV single_audio(int16_t left, int16_t right)
{
    ++sample_calls;
    add_sample(left, right);
}

static void run(const Api *api, bool second_pad, bool batched)
{
    polled = false;
    reads[0] = reads[1] = 0;
    unsigned int previous_videos = videos;
    unsigned int previous_batches = batches;
    unsigned int previous_sample_calls = sample_calls;
    api->retro_run();
    check(polled && reads[0] == 8 && reads[1] == (second_pad ? 8u : 0u),
          "One input snapshot per run and no queries for a disconnected pad");
    check(videos == previous_videos + 1u, "Exactly one video callback per run");
    check(batched ? batches == previous_batches + 1u && sample_calls == previous_sample_calls :
                   batches == previous_batches && sample_calls > previous_sample_calls,
          "Delivery uses the selected audio callback path only");
}

static void check_state_replay(const Api *api)
{
    size_t size = api->retro_serialize_size();
    check(size > 0 && size < 1024 * 1024, "Loaded content advertises a bounded state size");
    uint8_t *saved = malloc(size);
    uint8_t *after = malloc(size);
    uint8_t *replay = malloc(size);
    check(saved != NULL && after != NULL && replay != NULL, "Allocate state buffers");
    check(!api->retro_serialize(NULL, size) && !api->retro_serialize(saved, size - 1) &&
          api->retro_serialize(saved, size), "Serialize an exact-size state");
    uint8_t *wram = api->retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    uint8_t *battery = api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    replaying = true;
    samples = video_fingerprint = pcm_fingerprint = 0;
    for (unsigned int frame = 0; frame < 7; ++frame)
        run(api, true, true);
    check(api->retro_serialize_size() == size && api->retro_serialize(after, size) &&
          memcmp(saved, after, size) != 0, "State size stays fixed as the machine advances");
    uint64_t expected_samples = samples, expected_video = video_fingerprint, expected_pcm = pcm_fingerprint;
    check(!api->retro_unserialize(NULL, size) && !api->retro_unserialize(saved, size - 1),
          "Reject missing and truncated data");
    memcpy(replay, saved, size);
    replay[size / 2] ^= 0x80;
    check(!api->retro_unserialize(replay, size) && api->retro_serialize(replay, size) &&
          memcmp(replay, after, size) == 0, "Corrupt states leave the machine untouched");
    /* A valid checksum must not bypass range checks. Version 1 starts
       its payload at byte 24 with the little-endian master transition. */
    memcpy(replay, saved, size);
    memset(replay + 24, 0xff, 8);
    uint64_t checksum = UINT64_C(14695981039346656037);
    for (size_t i = 24; i < size; ++i)
        checksum = (checksum ^ replay[i]) * UINT64_C(1099511628211);
    for (size_t i = 0; i < 8; ++i)
        replay[16 + i] = (uint8_t)(checksum >> (i * 8));
    check(!api->retro_unserialize(replay, size) && api->retro_serialize(replay, size) &&
          memcmp(replay, after, size) == 0, "Out-of-range decoded timing leaves the machine untouched");
    memcpy(replay, saved, size);
    ++replay[7];
    check(!api->retro_unserialize(replay, size), "Reject an unsupported state version");
    wram[2047] ^= 0xff;
    if (battery != NULL)
        battery[0] ^= 0xff;
    api->retro_reset();
    check(api->retro_unserialize(saved, size) && api->retro_serialize(replay, size) &&
          memcmp(saved, replay, size) == 0, "Restore complete machine state, including RAM and pending reset");
    check(wram == api->retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM) &&
          battery == api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), "Restore retains memory ABI pointers");
    samples = video_fingerprint = pcm_fingerprint = 0;
    for (unsigned int frame = 0; frame < 7; ++frame)
        run(api, true, true);
    check(samples == expected_samples && video_fingerprint == expected_video && pcm_fingerprint == expected_pcm &&
          api->retro_serialize(replay, size) && memcmp(replay, after, size) == 0,
          "Restored game replays identical video, PCM, and machine state");
    replaying = false;
    free(replay);
    free(after);
    free(saved);
}

static void load_fixture(const Api *api, bool vertical)
{
    enum { PRG_OFFSET = 16, PRG_SIZE = 16384, IMAGE_SIZE = 16 + PRG_SIZE + 8192 };
    static const uint8_t header[PRG_OFFSET] = {0x4e, 0x45, 0x53, 0x1a, 1, 1};
    static const uint8_t program[] = {
        0x78,                         /* SEI */
        0x2c, 0x02, 0x20, 0x10, 0xfb, /* Wait for two vblanks and render. */
        0x2c, 0x02, 0x20, 0x10, 0xfb,
        0xa9, 0x08, 0x8d, 0x01, 0x20,
        0xa9, 0x01, 0x8d, 0x16, 0x40, /* $8010: latch both joypads. */
        0xa9, 0x00, 0x8d, 0x16, 0x40,
        0xad, 0x16, 0x40, 0x29, 1, 0x85, 0x00,
        0xad, 0x17, 0x40, 0x29, 1, 0x85, 0x01,
        0x4c, 0x10, 0x80
    };
    uint8_t *image = calloc(IMAGE_SIZE, 1);
    check(image != NULL, "Allocate the host's independent in-memory fixture");
    memcpy(image, header, sizeof header);
    image[6] = vertical ? 1 : 0;
    memcpy(image + PRG_OFFSET, program, sizeof program);
    image[PRG_OFFSET + 0x3ffd] = 0x80;
    struct retro_game_info info = {.path = "unopened.nes", .data = image, .size = IMAGE_SIZE};
    check(api->retro_load_game(&info), "Valid in-memory NROM must load through the DLL");
    check(!api->retro_load_game(&info), "Reject a second content load until unload");
    memset(image, 0, IMAGE_SIZE);
    free(image);
}

static uint64_t run_format(const Api *api, enum retro_pixel_format format, bool batched)
{
    accepted_format = format;
    offered_formats = 0;
    descriptor_count = 0;
    a_pressed[0] = true;
    a_pressed[1] = false;
    samples = 0;
    pcm_fingerprint = UINT64_C(14695981039346656037);
    api->retro_set_audio_sample_batch(batched ? batch_audio : NULL);
    load_fixture(api, false);
    unsigned int offers = format == RETRO_PIXEL_FORMAT_XRGB8888 ? 1u :
        format == RETRO_PIXEL_FORMAT_RGB565 ? 2u : 3u;
    check(offered_formats == offers && descriptor_count == 16, "Pixel negotiation and two-port labels");
    uint8_t *ram = api->retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    check(ram != NULL && api->retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 2048,
          "System RAM is available for independent host observation");
    check(api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) == NULL &&
          api->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == 0, "NROM has no battery save region");

    uint64_t edge = 24;
    for (unsigned int frame = 0; frame < 180; ++frame) {
        run(api, true, batched);
        edge += 341u * 262u * 8u;
        if ((frame & 1u) != 0)
            edge -= 8;
        uint64_t expected = edge * 528000u / 472500000u + 1u;
        if (samples != expected) {
            fprintf(stderr, "Frame %u sample count %llu, expected %llu\n", frame + 1u,
                    (unsigned long long)samples, (unsigned long long)expected);
            exit(EXIT_FAILURE);
        }
    }
    check(ram[0] == 1 && ram[1] == 0, "Joypad states propagate separately to the emulated program");
    a_pressed[0] = false;
    a_pressed[1] = true;
    run(api, true, batched);
    check(ram[0] == 0 && ram[1] == 1, "Changing both joypads takes effect within the next run");
    api->retro_set_controller_port_device(1, RETRO_DEVICE_NONE);
    run(api, false, batched);
    check(ram[0] == 0 && ram[1] == 0, "Disconnected controller has pulled-up raw data");
    api->retro_set_controller_port_device(1, RETRO_DEVICE_JOYPAD);

    ram[2047] = 0x9d;
    api->retro_reset();
    run(api, true, batched);
    check(ram[2047] == 0x9d, "Warm reset preserves system RAM");
    api->retro_unload_game();
    api->retro_unload_game();
    check(api->retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 0, "Unloaded RAM region is empty");
    return pcm_fingerprint;
}

static void check_palette_switches(const Api *api)
{
    static const struct {
        const char *choice;
        uint32_t rgb;
    } frames[] = {
        {"SD-NES", 0x646464},
        {"Persune GV-USB2 (NTSC-M)", 0x494949},
        {"Persune 2C02G (US)", 0x575757},
        {"Unknown palette", 0x575757}
    };
    accepted_format = RETRO_PIXEL_FORMAT_XRGB8888;
    palette_value = frames[0].choice;
    api->retro_set_audio_sample_batch(batch_audio);
    load_fixture(api, false);
    for (size_t frame = 0; frame < sizeof frames / sizeof frames[0]; ++frame) {
        palette_value = frames[frame].choice;
        expected_rgb = frames[frame].rgb;
        // The first choice must already be active from loading the game.
        palette_changed = frame > 0;
        run(api, true, true);
    }
    api->retro_unload_game();
    palette_value = NULL;
}

static void check_nrom_states(const Api *api)
{
    accepted_format = RETRO_PIXEL_FORMAT_XRGB8888;
    api->retro_set_audio_sample_batch(batch_audio);
    load_fixture(api, false);
    size_t size = api->retro_serialize_size();
    uint8_t *initial = malloc(size);
    check(initial != NULL && api->retro_serialize(initial, size), "State capture works at cold power");
    check_state_replay(api);
    api->retro_unload_game();
    check(api->retro_serialize_size() == 0 && !api->retro_unserialize(initial, size),
          "Loading a state requires a cartridge");
    load_fixture(api, true);
    check(!api->retro_unserialize(initial, size), "Reject a different image with the same mapper and sizes");
    api->retro_unload_game();
    load_fixture(api, false);
    check(api->retro_unserialize(initial, size), "A fresh session of the same ROM accepts its state");
    free(initial);
    api->retro_unload_game();
}

static void check_mmc1_save(const Api *api, bool battery)
{
    enum { HEADER = 16, PRG = 131072, CHR = 8192, RAM = 8192 };
    static const uint8_t program[] = {
        0x78,                         /* SEI */
        0xad, 0x00, 0x60, 0x85, 0x00, /* Copy the restored RAM byte to WRAM. */
        0xa9, 0xa7, 0x8d, 0xff, 0x7f, /* Write the last SRAM byte. */
        0xee, 0x00, 0xe0,             /* RMW writes bit 0 then 1. Only bit 0 counts. */
        0xa9, 1, 0x8d, 0x00, 0xe0,    /* With three zero writes, select PRG bank 2. */
        0xa9, 0, 0x8d, 0x00, 0xe0, 0x8d, 0x00, 0xe0, 0x8d, 0x00, 0xe0,
        0xad, 0x00, 0x80, 0x85, 0x01, /* Read the selected bank's marker. */
        0x4c, 0x23, 0xc0
    };
    uint8_t *image = calloc(HEADER + PRG + CHR, 1);
    check(image != NULL, "Allocate a banked MMC1 fixture");
    memcpy(image, "NES\x1a", 4);
    image[4] = 8;
    image[5] = 1;
    image[6] = battery ? 0x12 : 0x10;
    image[7] = 8;
    image[10] = battery ? 0x70 : 0;
    memcpy(image + HEADER + PRG - 16384, program, sizeof program);
    image[HEADER + 2 * 16384] = 0x42;
    image[HEADER + PRG - 3] = 0xc0;
    struct retro_game_info game_info = {.data = image, .size = HEADER + PRG + CHR};
    accepted_format = RETRO_PIXEL_FORMAT_XRGB8888;
    api->retro_set_audio_sample_batch(batch_audio);
    check(api->retro_load_game(&game_info), "Load admitted banked MMC1 image");
    uint8_t *ram = api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    check(api->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == (battery ? RAM : 0) &&
          (ram != NULL) == battery, "Expose only the battery-backed board's save region");
    if (ram != NULL)
        ram[0] = 0x59;
    run(api, true, true);
    const uint8_t *wram = api->retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    check(wram[1] == 0x42, "MMC1 RMW inhibit and PRG switching work through real CPU bus cycles");
    if (ram != NULL) {
        check(wram[0] == 0x59 && ram[RAM - 1] == 0xa7, "The guest and host share the entire save region");
        api->retro_reset();
        run(api, true, true);
        check(ram == api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) &&
              ram[0] == 0x59 && ram[RAM - 1] == 0xa7, "Warm reset preserves the save buffer");
        check_state_replay(api);
    }
    api->retro_unload_game();
    check(api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) == NULL &&
          api->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == 0, "Unload clears the save region");
    if (battery) {
        check(api->retro_load_game(&game_info), "Reload the battery board");
        ram = api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        check(ram != NULL && ram[0] == 0 && ram[RAM - 1] == 0, "Each load owns fresh save RAM");
        api->retro_unload_game();
    }
    free(image);
}

static void check_mmc3_ram(const Api *api, bool battery)
{
    enum { HEADER = 16, PRG = 131072, CHR = 8192, RAM = 8192 };
    static const uint8_t program[] = {
        0x78,
        0xa9, 0x80, 0x8d, 0x01, 0xa0, /* Enable writes. */
        0xad, 0x00, 0x60, 0x85, 0x00,
        0xa9, 0xa7, 0x8d, 0xff, 0x7f,
        0xa9, 0xc0, 0x8d, 0x01, 0xa0, /* Protect writes and keep reads enabled. */
        0xa9, 0x11, 0x8d, 0xff, 0x7f,
        0xad, 0xff, 0x7f, 0x85, 0x01,
        0xa9, 0x00, 0x8d, 0x01, 0xa0, /* Disconnect the RAM from the CPU bus. */
        0xad, 0xff, 0x7f, 0x85, 0x02,
        0x4c, 0, 0xe0
    };
    uint8_t *image = calloc(HEADER + PRG + CHR, 1);
    check(image != NULL, "Allocate an MMC3 RAM fixture");
    memcpy(image, "NES\x1a", 4);
    image[4] = 8;
    image[5] = 1;
    image[6] = battery ? 0x42 : 0x40;
    image[7] = 8;
    image[10] = battery ? 0x70 : 0x07;
    uint8_t *last_bank = image + HEADER + PRG - 8192;
    memcpy(last_bank, program, sizeof program);
    last_bank[sizeof program - 2u] = sizeof program - 3u;
    image[HEADER + PRG - 3] = 0xe0;

    struct retro_game_info game_info = {.data = image, .size = HEADER + PRG + CHR};
    check(api->retro_load_game(&game_info), "Load admitted MMC3 PRG RAM geometry");
    uint8_t *ram = api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    check(api->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == (battery ? RAM : 0) &&
          (ram != NULL) == battery, "MMC3 save region belongs only to TKROM");
    if (ram != NULL)
        ram[0] = 0x59;
    run(api, true, true);
    const uint8_t *wram = api->retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    check(wram[0] == (battery ? 0x59 : 0) && wram[1] == 0xa7 && wram[2] == 0x7f,
          "MMC3 honors write-enable, write-protect, and disabled RAM on the actual bus");
    if (ram != NULL) {
        check(ram[RAM - 1] == 0xa7, "Libretro and the MMC3 guest share battery storage");
        api->retro_reset();
        run(api, true, true);
        check(ram == api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) &&
              ram[0] == 0x59 && ram[RAM - 1] == 0xa7, "MMC3 warm reset retains battery storage");
        check_state_replay(api);
    }
    api->retro_unload_game();
    check(api->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) == NULL &&
          api->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == 0, "Unloaded MMC3 save region is empty");
    free(image);
}

static void check_local_state_replay(const Api *api, const char *path)
{
    enum { MAX_ROM_SIZE = 8 * 1024 * 1024 };
    uint8_t *image = malloc(MAX_ROM_SIZE + 1u);
    FILE *file = fopen(path, "rb");
    check(image != NULL && file != NULL, "Open the local ROM for save-state replay");
    size_t size = fread(image, 1, MAX_ROM_SIZE + 1u, file);
    check(!ferror(file) && fclose(file) == 0 && size <= MAX_ROM_SIZE, "Read the local ROM");
    struct retro_game_info info = {.data = image, .size = size};
    check(api->retro_load_game(&info), "Load the local ROM");
    free(image);
    replaying = true;
    for (unsigned int frame = 0; frame < 100; ++frame)
        run(api, true, true);
    check_state_replay(api);
    api->retro_unload_game();
    printf("Local ROM passed save-state replay: %s\n", path);
}

int main(int argc, char **argv)
{
    check(argc >= 2, "Usage: libretro_host <shared-library> [<local-rom> ...]");
    Library module = open_library(argv[1]);
    check(module != NULL, "Open the real shared library");
    Api api = load_api(module);
    check(api.retro_api_version() == RETRO_API_VERSION, "Libretro API version");
    struct retro_system_info info;
    api.retro_get_system_info(&info);
    check(!info.need_fullpath && !info.block_extract && strcmp(info.valid_extensions, "nes") == 0,
          "System info describes in-memory NES content");

    api.retro_set_environment(environment);
    check(palette_registered, "Palette options are registered when the environment is set");
    api.retro_set_video_refresh(video);
    api.retro_set_audio_sample(single_audio);
    api.retro_set_input_poll(poll_input);
    api.retro_set_input_state(get_input);
    api.retro_init();
    struct retro_system_av_info av;
    api.retro_get_system_av_info(&av);
    check(av.geometry.base_width == 256 && av.geometry.base_height == 240 &&
          av.geometry.max_width == 256 && av.geometry.max_height == 240 &&
          av.geometry.aspect_ratio > 1.33f && av.geometry.aspect_ratio < 1.34f &&
          av.timing.fps > 60.09 && av.timing.fps < 60.11 && av.timing.sample_rate == 48000 &&
          api.retro_get_region() == RETRO_REGION_NTSC, "NTSC geometry and sample timing");

    struct retro_game_info malformed = {.data = "NES", .size = 3};
    check(!api.retro_load_game(&malformed) && !api.retro_load_game(NULL) &&
          !api.retro_load_game_special(0, &malformed, 1), "Malformed and unsupported content is rejected");
    uint8_t state = 0;
    check(api.retro_serialize_size() == 0 && !api.retro_serialize(&state, 1) &&
          !api.retro_unserialize(&state, 1), "No save state exists without loaded content");
    api.retro_cheat_reset();
    api.retro_cheat_set(0, true, "123456");

    uint64_t expected = run_format(&api, RETRO_PIXEL_FORMAT_XRGB8888, true);
    check(run_format(&api, RETRO_PIXEL_FORMAT_RGB565, true) == expected,
          "Pixel negotiation does not change the deterministic PCM stream");
    check(run_format(&api, RETRO_PIXEL_FORMAT_0RGB1555, false) == expected,
          "Fallback pixel and audio callback formats preserve the PCM stream");
    palette_value = "SD-NES";
    expected_rgb = 0x646464;
    check(run_format(&api, RETRO_PIXEL_FORMAT_XRGB8888, true) == expected,
          "Selecting a palette preserves the deterministic PCM stream");
    check_palette_switches(&api);
    check_nrom_states(&api);
    check_mmc1_save(&api, true);
    check_mmc1_save(&api, false);
    check_mmc3_ram(&api, true);
    check_mmc3_ram(&api, false);
    for (int i = 2; i < argc; ++i)
        check_local_state_replay(&api, argv[i]);
    api.retro_deinit();
    api.retro_deinit();
    close_library(module);
    return EXIT_SUCCESS;
}
