//
// webui_profiles.cpp - the web UI's profile endpoints: the profiles with
// what each sets up, switching, renaming and deleting.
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
// The profiles come from the core (src/profiles/), each one's summary from
// src/port/profile_summary.c, as the menu's.
//
// Modified for BMApple2: an Apple's summary, and KEGS's config.kegs, which
// each profile has too.
//

#include "webui_profiles.h"
#include "webui.h"

#if BMC64_WEBUI

#include "webui_fs.h"
#include "webui_http.h"

#include <circle/logger.h>
#include <circle/sched/scheduler.h>

#include <stdio.h>
#include <string.h>

#include "../port/profile_summary.h"
#include "../profiles/profiles.h"
#include "../settings.h"

// In src/port/platform.c.
extern "C" void bmapple2_request_power(int power_off);

using webhttp::CChunkedResponse;
using webhttp::SendResponse;
using webhttp::SendText;

namespace {

const char WEBUI_LOG[] = "webui";

// Most profiles sent. Off the task's stack; one request is handled at a time.
const int PROFILES_MAX_SENT = 64;
ProfileInfo s_profiles[PROFILES_MAX_SENT];

void WriteField(CChunkedResponse *r, const char *name, const char *value,
                boolean first = FALSE) {
  r->Printf("%s\"%s\":", first ? "" : ",", name);
  WebUiFsWriteJson(r, value);
}

void WriteFile(CChunkedResponse *r, const char *name, const char *id,
               const char *file, boolean first = FALSE) {
  char path[PROFILES_MAX_PATH_LEN];
  profiles_path(id, file, path, sizeof(path));
  WriteField(r, name, path, first);
}

void WriteProfile(CChunkedResponse *r, const ProfileInfo *info, boolean first) {
  boolean is_main = strcmp(info->id, PROFILES_MAIN_ID) == 0;
  r->Write(first ? "{" : ",{");
  WriteField(r, "id", info->id, TRUE);
  WriteField(r, "name", info->name);
  r->Write(",\"files\":{");
  if (!is_main) WriteFile(r, "profile", info->id, "profile.txt", TRUE);
  WriteFile(r, "settings", info->id, SETTINGS_FILE, is_main);
  WriteFile(r, "kegs", info->id, KEGS_CONFIG_FILE);

  ProfileSummary s;
  bmapple2_profile_summary(info->id, &s);
  r->Write("},\"summary\":{");
  WriteField(r, "machine", s.machine, TRUE);
  WriteField(r, "fujinet", s.fujinet);
  WriteField(r, "monitor", s.monitor);
  r->Write(",\"disks\":[");
  for (int i = 0; i < PROFILE_SUMMARY_DISKS; i++) {
    if (i > 0) r->Write(",");
    WebUiFsWriteJson(r, s.disk[i]);
  }
  r->Write("]");
  r->Write("}}");
}

void SendOk(CSocket *socket) {
  const char *ok = "{\"ok\":true}";
  SendResponse(socket, 200, "OK", "application/json", ok, (unsigned) strlen(ok));
}

// The profile named by the query's id: Main or one in the list. FALSE,
// with the error sent, if there's none.
boolean FindProfile(CSocket *socket, const char *query, ProfileInfo *found) {
  char id[PROFILES_MAX_ID_LEN + 1];
  if (!webhttp::QueryParam(query, "id", id, sizeof(id)) || id[0] == '\0') {
    SendText(socket, 400, "Bad Request", "missing id\n");
    return FALSE;
  }
  int n = profiles_list(s_profiles, PROFILES_MAX_SENT);
  boolean ok = FALSE;
  for (int i = 0; i < n && !ok; i++) {
    if (strcmp(s_profiles[i].id, id) == 0) {
      *found = s_profiles[i];
      ok = TRUE;
    }
  }
  if (!ok) SendText(socket, 404, "Not Found", "no such profile\n");
  return ok;
}

boolean IsRunning(const ProfileInfo *info) {
  return strcmp(info->id, profiles_running()->id) == 0;
}

}  // namespace

void WebUiProfiles(CSocket *socket) {
  int n = profiles_list(s_profiles, PROFILES_MAX_SENT);

  CChunkedResponse r(socket, 200, "OK", "application/json");
  r.Write("{");
  WriteField(&r, "running", profiles_running()->id, TRUE);
  WriteField(&r, "message", profiles_boot_message());
  r.Write(",\"profiles\":[");
  for (int i = 0; i < n; i++) WriteProfile(&r, &s_profiles[i], i == 0);
  r.Write("]}");
  r.Finish();
}

void WebUiProfileSwitch(CSocket *socket, const char *query) {
  ProfileInfo info;
  if (!FindProfile(socket, query, &info)) return;
  if (IsRunning(&info)) {
    SendText(socket, 409, "Conflict", "already running\n");
    return;
  }
  if (profiles_switch_to(info.id) != PROFILES_OK) {
    SendText(socket, 500, "Internal Server Error", "can't switch\n");
    return;
  }
  const char *ok = "{\"ok\":true}";
  SendResponse(socket, 202, "Accepted", "application/json", ok,
               (unsigned) strlen(ok));
  CLogger::Get()->Write(WEBUI_LOG, LogNotice, "Switch to profile %s requested via web UI",
                        info.id);
  CScheduler::Get()->MsSleep(250);  // give the socket time to flush
  // Queued for the emulator, which writes out the disk images and restarts.
  bmapple2_request_power(0);
}

void WebUiProfileRename(CSocket *socket, const char *query) {
  ProfileInfo info;
  char name[PROFILES_MAX_NAME_LEN + 1];
  if (!FindProfile(socket, query, &info)) return;
  if (strcmp(info.id, PROFILES_MAIN_ID) == 0) {
    SendText(socket, 403, "Forbidden", "Main can't be renamed\n");
    return;
  }
  if (!webhttp::QueryParam(query, "name", name, sizeof(name))) {
    SendText(socket, 400, "Bad Request", "missing or too long name\n");
    return;
  }
  // The menu's font: printable ASCII only.
  for (const char *p = name; *p != '\0'; p++) {
    if (*p < 0x20 || (unsigned char) *p >= 0x7F) {
      SendText(socket, 400, "Bad Request", "name must be plain ASCII\n");
      return;
    }
  }
  if (profiles_rename(info.id, name) != PROFILES_OK) {
    SendText(socket, 400, "Bad Request", "can't rename\n");
    return;
  }
  SendOk(socket);
}

void WebUiProfileDelete(CSocket *socket, const char *query) {
  ProfileInfo info;
  if (!FindProfile(socket, query, &info)) return;
  if (strcmp(info.id, PROFILES_MAIN_ID) == 0) {
    SendText(socket, 403, "Forbidden", "Main can't be deleted\n");
    return;
  }
  if (IsRunning(&info)) {
    SendText(socket, 409, "Conflict", "the running profile can't be deleted\n");
    return;
  }
  if (profiles_delete(info.id) != PROFILES_OK) {
    SendText(socket, 500, "Internal Server Error", "can't delete (its folder may hold other files)\n");
    return;
  }
  SendOk(socket);
}

#endif  // BMC64_WEBUI
