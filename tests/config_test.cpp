// SPDX-License-Identifier: MIT
// Config load/save: layering, unknown keys kept, bad values reported.

#include "application_config.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

std::filesystem::path dir;

std::string write(const char* name, const std::string& text) {
    const auto path = (dir / name).string();
    std::ofstream(path) << text;
    return path;
}

std::string read(const std::string& path) {
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void test_layering() {
    const auto system = write("system.conf",
                              "[application]\ndark_mode=yes\n\n[gnss]\nauto_satellite_output=no\n");
    const auto user = write("user.conf", "[application]\ndark_mode=no\n[display]\nspeed_unit=kn\n");
    app::ApplicationConfig c;
    std::string error;
    CHECK(app::load_application_config(system, c, error));
    CHECK(app::load_application_config(user, c, error));
    CHECK(!c.dark_mode);                  // user wins
    CHECK(!c.auto_satellite_output);      // only in the system file: kept
    CHECK(c.speed_unit == 2);
    CHECK(c.coordinates == 0);            // default
}

void test_bad_value_keeps_rest() {
    const auto path = write("bad.conf", "[display]\nspeed_unit=furlongs\ncoordinates=dms\nsky_prn=yes\n");
    app::ApplicationConfig c;
    std::string error;
    CHECK(!app::load_application_config(path, c, error));
    CHECK(error.find("speed_unit") != std::string::npos);
    CHECK(c.speed_unit == 0);
    CHECK(c.coordinates == 1);
    CHECK(c.sky_prn);
}

void test_save_round_trip() {
    const auto path = write("save.conf",
                            "# my notes\n[application]\ndark_mode=yes\ncustom=1\n\n[other]\nkeep=me\n");
    app::ApplicationConfig c;
    c.dark_mode = false;
    c.start_page = 2;
    c.last_page = "history";
    c.speed_unit = 3;
    c.coordinates = 2;
    c.sky_prn = true;
    c.auto_satellite_output = false;
    c.record_nmea = true;
    std::string error;
    CHECK(app::save_application_config(path, c, error));
    const auto text = read(path);
    CHECK(text.find("# my notes") != std::string::npos);
    CHECK(text.find("custom=1") != std::string::npos);
    CHECK(text.find("[other]\nkeep=me") != std::string::npos);
    CHECK(text.find("dark_mode=no") != std::string::npos);
    CHECK(text.find("dark_mode=yes") == std::string::npos);
    CHECK(text.find("start_page=last\nlast_page=history\n") != std::string::npos);
    CHECK(text.find("[display]\nspeed_unit=mph\ncoordinates=ddm\nsky_prn=yes") != std::string::npos);
    CHECK(text.find("[gnss]\nauto_satellite_output=no\nrecord_nmea=yes") != std::string::npos);
    CHECK(!std::filesystem::exists(path + ".tmp"));

    app::ApplicationConfig back;
    CHECK(app::load_application_config(path, back, error));
    CHECK(!back.dark_mode && back.start_page == 2 && back.last_page == "history");
    CHECK(back.speed_unit == 3 && back.coordinates == 2 && back.sky_prn && !back.auto_satellite_output);
    CHECK(back.record_nmea);

    // Saving again changes nothing.
    CHECK(app::save_application_config(path, c, error));
    CHECK(read(path) == text);
}

void test_new_file() {
    const auto path = (dir / "sub" / "new.conf").string();
    app::ApplicationConfig c;
    std::string error;
    CHECK(app::save_application_config(path, c, error));
    app::ApplicationConfig back;
    back.auto_satellite_output = false;
    CHECK(app::load_application_config(path, back, error));
    CHECK(back.auto_satellite_output);
    CHECK(!back.record_nmea);  // off unless asked for
}

}  // namespace

int main() {
    dir = std::filesystem::temp_directory_path() / ("gnss-info-config-test-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    test_layering();
    test_bad_value_keeps_rest();
    test_save_round_trip();
    test_new_file();
    std::filesystem::remove_all(dir);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
