//
// profiles.js
//
// BMC64 - A bare metal Commodore emulator for Raspberry Pi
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
// Modified for BMA800XL from BMC64's src/webui/assets/js/profiles.js: the
// device sends each profile with its summary (GET /api/profiles), so no
// files are read or parsed here; no machines, Start once, categories or
// drive slots; switching, renaming and deleting through /api/profiles/*;
// Atari summary rows.
//
// Modified for BMApple2: an Apple's summary rows, and KEGS's config.kegs, which
// each profile has too; the browser's own questions, as in the other pages.
//
// The Profiles page: every profile, what each sets up, and switching to one. New profiles are made in the BMApple2 menu (F10).
//

import { $ } from "./util.js";
import * as api from "./api.js";
import { openEditor } from "./editor.js";
import { filesHash } from "./files.js";
import { toggleMenu } from "./menu.js";

const VOL = "SD";
const MAIN_ID = "main";
let loading = false;
let running = "";

function setMsg(text, isErr) {
  $("pf-status").className = "msg" + (isErr ? " err" : "");
  $("pf-status").textContent = text;
}

function el(tag, className, text) {
  const e = document.createElement(tag);
  if (className) e.className = className;
  if (text !== undefined) e.textContent = text;
  return e;
}

const baseName = (path) => path.slice(path.lastIndexOf("/") + 1);

async function editFile(path) {
  const result = await openEditor({ vol: VOL, path, name: baseName(path) });
  if (result.saved && !result.rebooting) loadProfiles();
}

// Text that is cut in the middle when it doesn't fit, so a file name's end
// (its extension) stays readable.
function midCut(text) {
  const v = el("span", "v mid");
  const at = text.length - 10;
  if (at > 0) v.appendChild(el("span", "head", text.slice(0, at)));
  v.appendChild(el("span", "tail", at > 0 ? text.slice(at) : text));
  v.title = text;
  return v;
}

// Label / value rows, each left out when it has nothing to say.
function summaryRows(s) {
  const rows = el("div", "pf-rows");
  const add = (key, value, file) => {
    if (!value) return;
    const row = el("span", "pf-row");
    row.appendChild(el("span", "k", key));
    row.appendChild(file ? midCut(value) : el("span", "v", value));
    rows.appendChild(row);
  };
  // As profile_summary.h orders them.
  ["Slot 6 dr 1", "Slot 6 dr 2", "Slot 5 dr 1", "Slot 5 dr 2",
   "Slot 7 dr 1", "Slot 7 dr 2"].forEach((drive, i) => add(drive, s.disks[i], true));
  add("FujiNet", s.fujinet);
  add("Monitor", s.monitor);
  return rows;
}

function profileCard(p) {
  const s = p.summary;
  const isRunning = p.id === running;
  const card = el("article", "pf-card");
  if (p.id === MAIN_ID) card.classList.add("pf-main");
  if (isRunning) card.classList.add("running");

  const top = el("div", "pf-top");
  top.appendChild(el("span", "pf-chip", s.machine));
  if (isRunning) top.appendChild(el("span", "pf-badge", "Running"));
  card.appendChild(top);
  card.appendChild(el("div", "pf-name", p.name));
  card.appendChild(summaryRows(s));

  const bar = el("div", "pf-actions");
  if (!isRunning) {
    const b = el("button", "btn btn-primary pf-switch", "▶ Switch to");
    b.type = "button";
    b.title = "Reboot into " + p.name;
    b.addEventListener("click", () => switchTo(p));
    bar.appendChild(b);
  }
  // The profile's files as quiet links; the rarer actions behind ⋯.
  const files = el("div", "pf-files");
  const link = (label, path) => {
    if (!path) return;
    const b = el("button", "btn pf-file", "✎ " + label);
    b.type = "button";
    b.title = "Edit " + path;
    b.addEventListener("click", () => editFile(path));
    files.appendChild(b);
  };
  link("profile", p.files.profile);
  link("settings", p.files.settings);
  link("disks", p.files.kegs);
  if (p.id !== MAIN_ID) {
    const items = [
      { label: "Open folder", run: () => { location.hash = filesHash("/profiles/" + p.id); } },
      { label: "Rename…", run: () => renameProfile(p) },
      // As in the menu, the running profile can't be deleted.
      ...(isRunning ? [] : [{ label: "Delete", danger: true, run: () => deleteProfile(p) }]),
    ];
    const b = el("button", "btn act-btn pf-more", "⋯");
    b.type = "button";
    b.title = "More for " + p.name;
    b.setAttribute("aria-haspopup", "menu");
    b.setAttribute("aria-expanded", "false");
    b.addEventListener("click", () => toggleMenu(b, items));
    files.appendChild(b);
  }
  bar.appendChild(files);
  card.appendChild(bar);
  return card;
}

// ---- switching ----

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
let restart = null;

// A pop-up that can't be closed while BMApple2 reboots.
function showRestart(title, text, closable) {
  if (!restart) {
    restart = el("dialog", "card pf-restart");
    restart.append(el("div", "pf-spinner"), el("h2"), el("p"));
    const close = el("button", "btn", "Close");
    close.type = "button";
    close.addEventListener("click", () => restart.close());
    restart.appendChild(close);
    restart.addEventListener("cancel", (ev) => {
      if (!restart.querySelector(".btn").hidden) return;
      ev.preventDefault();
    });
    document.body.appendChild(restart);
  }
  restart.querySelector("h2").textContent = title;
  restart.querySelector("p").textContent = text;
  restart.querySelector(".pf-spinner").hidden = closable;
  restart.querySelector(".btn").hidden = !closable;
  if (!restart.open) restart.showModal();
}

async function switchTo(p) {
  if (!confirm("Switch to " + p.name + "?\n\n" +
               "BMApple2 reboots into it, and starts it at every power-on. " +
               "Anything not saved in the emulator is lost.")) return;

  let uptime = Infinity;
  try {
    uptime = (await api.getStatus()).uptime_secs;
  } catch (e) {
    /* checked again below */
  }
  try {
    await api.switchProfile(p.id);
  } catch (e) {
    setMsg("Could not switch to " + p.name + ": " + e.message, true);
    return;
  }
  showRestart("Switching to " + p.name + "…",
              "BMApple2 is rebooting. This page reconnects by itself.", false);
  // Back when it answers again with a shorter uptime, or after it went
  // offline.
  let wentDown = false;
  const giveUp = Date.now() + 120000;
  while (Date.now() < giveUp) {
    await sleep(1500);
    let s = null;
    try {
      s = await api.getStatus();
    } catch (e) {
      if (e.status === 401) {
        restart.close();
        setMsg("Authentication required: reload the page and enter the PIN.", true);
        return;
      }
    }
    if (!s) {
      wentDown = true;
    } else if (wentDown || s.uptime_secs < uptime) {
      restart.close();
      await loadProfiles();
      return;
    }
  }
  showRestart("Still waiting for BMApple2",
              "It hasn't come back yet. Reload this page once it has.", true);
}

// ---- rename / delete ----

// As the menu's Rename: only the name changes, not the folder.
async function renameProfile(p) {
  const name = (prompt("Rename " + p.name + " to:", p.name) || "").trim();
  if (!name || name === p.name) return;
  try {
    await api.renameProfile(p.id, name);
  } catch (e) {
    setMsg("Could not rename " + p.name + ": " + e.message, true);
    return;
  }
  await loadProfiles();
  setMsg("Renamed " + p.name + " to " + name + ".");
}

async function deleteProfile(p) {
  if (!confirm("Delete " + p.name + "?\n\n" +
               "Its settings are deleted; the disk images stay. This can't be undone.")) return;
  try {
    await api.deleteProfile(p.id);
  } catch (e) {
    setMsg("Could not delete " + p.name + ": " + e.message, true);
    return;
  }
  await loadProfiles();
  setMsg("Deleted " + p.name + ".");
}

// ---- the page ----

export async function loadProfiles() {
  if (loading) return;
  loading = true;
  setMsg("Loading…");
  try {
    const data = await api.getProfiles();
    running = data.running;
    $("pf-warn").hidden = !data.message;
    $("pf-warn").textContent = data.message;
    const list = $("pf-list");
    list.replaceChildren(...data.profiles.map(profileCard));
    const n = data.profiles.length - 1;
    setMsg(n === 0
      ? "No profiles yet. Make one in the BMApple2 menu (F10): Profiles, New from Current Settings."
      : "New profiles are made in the BMApple2 menu (F10): Profiles, New from Current Settings.");
  } catch (e) {
    setMsg("Could not read the profiles: " + e.message, true);
  } finally {
    loading = false;
  }
}

export function initProfiles() {
  $("pf-refresh").addEventListener("click", loadProfiles);
  $("pf-shared").addEventListener("click", () => editFile("/bmapple2.cfg"));
}
