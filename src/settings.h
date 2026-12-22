//
// settings.h
//
// BMApple2 - A bare metal Apple IIgs emulator for Raspberry Pi
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//
// The settings the BMApple2 menu saves in bmapple2.cfg (key=value lines, #
// comments), with profiles (src/profiles/).
//
// Main's are all in /bmapple2.cfg. While another profile runs, its own
// settings are in /profiles/<id>/bmapple2.cfg, and the shared ones, the same
// in every profile (the network, the display and sound output...), still in
// /bmapple2.cfg. Main's own settings there are left as they are.
//
// Doesn't depend on Circle: the simulator (tools/hostsim) and
// tools/profiles_test use it as it is.
//

#ifndef BMAPPLE2_SETTINGS_H
#define BMAPPLE2_SETTINGS_H

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS_FILE "bmapple2.cfg"
// KEGS's own settings, disks and battery RAM, which each profile has too
// (read and written by KEGS: src/port/platform.c).
#define KEGS_CONFIG_FILE "config.kegs"

// Finds the running profile (profiles_boot_init) and reads its settings.
// Call once the SD card is mounted.
void settings_load(void);

// The value of a setting, or NULL if the files don't have it.
const char *settings_get(const char *name);

// Changes a setting in memory; settings_save() writes them. Both return 0
// if they can't.
int settings_set(const char *name, const char *value);
int settings_save(void);

// Writes the settings a profile keeps, as they are now, into profile ID's
// bmapple2.cfg. Returns 0 if it can't.
int settings_save_to_profile(const char *id);

// 1 for a setting that is the same in every profile.
int settings_shared(const char *name);

#ifdef __cplusplus
}
#endif

#endif
