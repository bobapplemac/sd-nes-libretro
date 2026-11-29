#include "bus.h"
#include "controller.h"
#include "ram.h"
#include "reset.h"

#include <stdio.h>
#include <stdlib.h>

static void check(bool pass, const char *description)
{
    if (!pass) {
        fprintf(stderr, "%s\n", description);
        exit(EXIT_FAILURE);
    }
}

static void check_bus(void)
{
    SdnesBus bus;
    sdnes_bus_power(&bus, true, 0);
    sdnes_bus_set_external(&bus, 0x96);
    sdnes_bus_resolve(&bus, 0);
    sdnes_bus_set_external(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_retain_transfer(&bus, false);
    check(bus.resolution_pending && bus.sample.driven == 0xff && bus.sample.value == 0x96,
          "Release preserves the closing sample until settlement");
    sdnes_bus_resolve(&bus, 0);
    check(bus.sample.driven == 0 && bus.sample.known == 0xff && bus.sample.value == 0x96,
          "CPU open bus retains completed external data");

    sdnes_bus_set_chip(&bus, 0xa5);
    sdnes_bus_set_external(&bus, 0x3c);
    sdnes_bus_resolve(&bus, 0xff);
    check(bus.sample.value == 0x24 && bus.sample.conflict == 0x99 && bus.sample.known == 0xff,
          "NROM contention resolves low and preserves the conflict mask");
    sdnes_bus_resolve(&bus, 0);
    check(bus.sample.value == 0x24 && bus.sample.conflict == 0x99 && bus.sample.known == 0x66,
          "Unqualified opposing drivers make only the conflicting bits unknown");
    sdnes_bus_retain_transfer(&bus, false);
    sdnes_bus_set_chip(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_set_external(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_resolve(&bus, 0);
    check(bus.sample.value == 0xb4, "Unknown bits preserve the older retained data");

    sdnes_bus_power(&bus, true, 0);
    sdnes_bus_set_external(&bus, 0xa0);
    sdnes_bus_set_controller(&bus, 1);
    sdnes_bus_resolve(&bus, SDNES_CONTROLLER_DRIVE_MASK);
    check(bus.sample.value == 0xa0 && bus.sample.conflict == 1 && bus.sample.known == 0xff,
          "Cartridge ROM and controller contention settles low on D0");
    sdnes_bus_retain_transfer(&bus, true);
    sdnes_bus_set_external(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_set_controller(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_resolve(&bus, 0);
    check(bus.sample.value == 0xa1, "Qualified overlap retains the controller's asserted bit");

    sdnes_bus_power(&bus, false, 0);
    sdnes_bus_set_chip(&bus, 0xb2);
    sdnes_bus_resolve(&bus, 0);
    check(bus.sample.value == 0xb2 && bus.sample.known == 0xff, "PPU address drive is fully known");
    sdnes_bus_set_chip(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_resolve(&bus, 0);
    check(bus.sample.value == 0 && bus.sample.known == 0 && bus.sample.driven == 0,
          "Released PPU AD bus has no retained data");
}

static void check_controller(void)
{
    SdnesController ports[2];
    sdnes_controller_power(&ports[0]);
    sdnes_controller_power(&ports[1]);
    ports[0].buttons = 0x81;
    ports[1].buttons = 0x02;
    sdnes_controller_settle(&ports[0], true, true);
    sdnes_controller_settle(&ports[0], true, false);
    sdnes_controller_settle(&ports[1], true, false);
    check(ports[0].shift_register == 0x7e && ports[1].shift_register == 0xfd,
          "Both ports load their own active-low button state");
    sdnes_controller_settle(&ports[0], false, true);
    ports[0].buttons = 0;

    static const bool expected_pressed[] = {
        true, false, false, false, false, false, false, true, true, true
    };
    for (unsigned int read = 0; read < sizeof expected_pressed / sizeof expected_pressed[0]; ++read) {
        sdnes_controller_settle(&ports[0], false, true);
        bool selected = sdnes_controller_serial_data_n(&ports[0]);
        sdnes_controller_settle(&ports[0], false, true);
        check(selected == sdnes_controller_serial_data_n(&ports[0]),
              "Continuous selection must not shift a bit");
        check(selected != expected_pressed[read], "Controller serial bit order");
        sdnes_controller_settle(&ports[0], false, false);
    }
    sdnes_controller_settle(&ports[1], false, false);
    check(ports[1].shift_register == 0xfd, "Port 1 reads do not shift port 2");

    sdnes_controller_settle(&ports[0], true, true);
    ports[0].buttons = 1;
    sdnes_controller_settle(&ports[0], true, true);
    check(!sdnes_controller_serial_data_n(&ports[0]), "Held parallel load refreshes live inputs");
    ports[0].buttons = 2;
    sdnes_controller_settle(&ports[0], false, false);
    check(ports[0].shift_register == 0xfd, "Falling parallel load captures before a read-end clock");
}

static void check_ram(void)
{
    SdnesRam ram = {0};
    SdnesBus bus;
    sdnes_bus_power(&bus, false, 0);
    sdnes_bus_set_chip(&bus, 0x3c);
    sdnes_bus_resolve(&bus, 0);
    sdnes_ram_hold_write(&ram, 0x0010);
    sdnes_bus_set_chip(&bus, 0x96);
    sdnes_bus_resolve(&bus, 0);
    sdnes_ram_hold_write(&ram, 0x0811);
    check(sdnes_ram_read(&ram, 0x0011) == 0, "RAM does not store while the write window is open");
    sdnes_bus_set_chip(&bus, 0xc7);
    check(sdnes_ram_close_write(&ram, bus.sample), "Close a fully known write");
    check(sdnes_ram_read(&ram, 0x0010) == 0 && sdnes_ram_read(&ram, 0x0011) == 0x96,
          "Closing write uses the last selected physical address and old settled byte");
    sdnes_bus_resolve(&bus, 0);
    check(sdnes_ram_close_write(&ram, bus.sample) && sdnes_ram_read(&ram, 0x1811) == 0x96,
          "Continued deselection cannot repeat the write");
    sdnes_ram_hold_write(&ram, 0x0011);
    sdnes_bus_set_chip(&bus, SDNES_BUS_RELEASED);
    sdnes_bus_resolve(&bus, 0);
    check(!sdnes_ram_close_write(&ram, bus.sample), "Undefined closing data faults");
    sdnes_bus_set_chip(&bus, 0x22);
    sdnes_bus_resolve(&bus, 0);
    check(sdnes_ram_close_write(&ram, bus.sample) && sdnes_ram_read(&ram, 0x0011) == 0x96,
          "A fault consumes the window without changing storage");
}

static void check_reset(void)
{
    SdnesReset reset = {0};
    sdnes_reset_request(&reset);
    check(!reset.released && sdnes_reset_cycle_boundary(&reset) && reset.released,
          "Power-on reset releases at the first cycle boundary");
    check(!sdnes_reset_cycle_boundary(&reset), "Ordinary CPU cycles leave reset released");
    sdnes_reset_request(&reset);
    sdnes_reset_request(&reset);
    check(reset.released && sdnes_reset_cycle_boundary(&reset) && !reset.released,
          "Warm reset requests assert only at the cycle boundary");
    sdnes_reset_request(&reset);
    check(sdnes_reset_cycle_boundary(&reset) && reset.released,
          "A warm reset request cannot extend a held reset");
}

int main(void)
{
    check_bus();
    check_controller();
    check_ram();
    check_reset();
    return EXIT_SUCCESS;
}
