//
// webui_media.cpp - the web UI's media endpoints: what is in the Atari's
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
// Adapted from BMC64's src/webui/webui_fs.cpp (WebUiFsDriveAttach,
// WebUiFsDrivesJson), by way of BMA800XL's and BMCoco's webui_media.cpp;
// the record comes from the emulator through src/port/web_media.h.
//
// Modified for BMApple2: KEGS's drives in slots 5, 6 and 7, with their own
// GET /api/drives.
//

#include "webui_media.h"
#include "webui.h"

#if BMC64_WEBUI

#include "webui_fs.h"
#include "webui_http.h"

#include <circle/sched/scheduler.h>
#include <circle/timer.h>
#include <circle/types.h>

#include <stdlib.h>
#include <string.h>

#include "../port/web_media.h"

using webhttp::CChunkedResponse;

namespace {

// How long GET /api/drives waits for the emulator's record: it answers at
// the end of its frame. After that the last record is used.
const unsigned WEBUI_MEDIA_WAIT_MS = 250;

// Large: kept off the task's stack. One request is handled at a time.
struct bmapple2_media s_media;

void WriteDrive(CChunkedResponse *r, int slot, int drive, const char *path,
                boolean first = FALSE) {
  r->Printf("%s{\"slot\":%d,\"drive\":%d,\"path\":", first ? "" : ",", slot,
            drive);
  WebUiFsWriteJson(r, path);
  r->Write("}");
}

// A small number from the query, or -1.
int Number(const char *query, const char *name) {
  char text[4];
  if (!webhttp::QueryParam(query, name, text, sizeof(text)) || text[0] == '\0') {
    return -1;
  }
  for (const char *p = text; *p != '\0'; p++) {
    if (*p < '0' || *p > '9') return -1;
  }
  return atoi(text);
}

// The query's slot and drive. FALSE, with the error sent, if there's no such
// drive.
boolean FindDrive(CSocket *socket, const char *query, int *slot, int *drive) {
  *slot = Number(query, "slot");
  *drive = Number(query, "drive");
  if (bmapple2_media_drive_valid(*slot, *drive)) return TRUE;
  webhttp::SendText(socket, 400, "Bad Request", "no such slot or drive\n");
  return FALSE;
}

// Answers a request the emulator was given: 202, or 503 if its queue was
// full.
void SendQueued(CSocket *socket, int queued) {
  if (!queued) {
    webhttp::SendText(socket, 503, "Service Unavailable",
                      "too many disk requests waiting\n");
    return;
  }
  const char *ok = "{\"ok\":true}";
  webhttp::SendResponse(socket, 202, "Accepted", "application/json", ok,
                        (unsigned) strlen(ok));
}

}  // namespace

void WebUiMediaDrives(CSocket *socket) {
  unsigned ticket = bmapple2_request_media();
  const u64 start = CTimer::GetClockTicks64();
  while (!bmapple2_media_get(ticket, &s_media) &&
         CTimer::GetClockTicks64() - start < WEBUI_MEDIA_WAIT_MS * (CLOCKHZ / 1000)) {
    CScheduler::Get()->MsSleep(2);
  }

  CChunkedResponse r(socket, 200, "OK", "application/json");
  r.Write("{\"drives\":[");
  for (int i = 0; i < 2; i++) WriteDrive(&r, 6, i + 1, s_media.slot6[i], i == 0);
  for (int i = 0; i < 2; i++) WriteDrive(&r, 5, i + 1, s_media.slot5[i]);
  for (int i = 0; i < BMAPPLE2_MEDIA_SLOT7_DRIVES; i++) {
    if (i == 0 || s_media.slot7[i][0] != '\0') {
      WriteDrive(&r, 7, i + 1, s_media.slot7[i]);
    }
  }
  r.Printf("],\"fujinet\":%d}", s_media.fujinet);
  r.Finish();
}

void WebUiMediaDriveAttach(CSocket *socket, const char *query) {
  int slot, drive;
  char volume_path[BMAPPLE2_MEDIA_PATH_MAX];
  if (!FindDrive(socket, query, &slot, &drive) ||
      !WebUiFsResolveDisk(socket, query, volume_path, sizeof(volume_path))) {
    return;
  }
  // KEGS decides whether it can use the image; /api/drives shows whether it
  // went in.
  SendQueued(socket, bmapple2_request_disk_insert(slot, drive, volume_path));
}

void WebUiMediaDriveDetach(CSocket *socket, const char *query) {
  int slot, drive;
  if (!FindDrive(socket, query, &slot, &drive)) return;
  SendQueued(socket, bmapple2_request_disk_eject(slot, drive));
}

#endif  // BMC64_WEBUI
