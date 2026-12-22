//
// webui_media.h - the web UI's media endpoints: what is in the Atari's
// drives, cartridge slot and cassette recorder, and inserting and ejecting.
//
// BMA800XL - A bare metal Atari 800XL emulator for Raspberry Pi
// Copyright (C) 2026 aminch <https://github.com/aminch>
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
// Sources: BMC64's src/webui/webui_fs.h (WebUiFsDriveAttach,
// WebUiFsDrivesJson), by way of BMA800XL's and BMCoco's webui_media.h.
//
// Modified for BMApple2: KEGS's drives in slots 5, 6 and 7, with their own
// GET /api/drives.
//

#ifndef _webui_media_h
#define _webui_media_h

class CSocket;

// GET /api/drives: {"drives":[{"slot":6,"drive":1,"path":"SD:/disks/x.dsk"},
// ...],"fujinet":0}, the path as KEGS has it, "" for an empty drive. Slots 6
// and 5 have two drives each; of slot 7's 16, the first and those with a
// disk are listed. "fujinet" is how many devices a FujiNet has put before
// slot 7's drives. Asks the emulator for an up-to-date record and waits for
// it briefly.
void WebUiMediaDrives(CSocket *socket);

// POST /api/drive/attach?slot=6&drive=1&vol=SD&path=/dir/file.dsk
void WebUiMediaDriveAttach(CSocket *socket, const char *query);
// POST /api/drive/detach?slot=6&drive=1
void WebUiMediaDriveDetach(CSocket *socket, const char *query);

#endif
