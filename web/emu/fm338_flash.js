// SPDX-License-Identifier: GPL-3.0-only
import { Updater } from "./fm1ota.js";
import { logicalImage, productOf } from "./fm1pkg.js";

const fm338Product = "FM-1_338";
const flashOpen = document.getElementById("fm338-flash-open");
const flashDialog = document.getElementById("fm338-flash");
const flashFile = document.getElementById("fm338-flash-file");
const flashInstall = document.getElementById("fm338-flash-install");
const flashClose = document.getElementById("fm338-flash-close");
const flashStatus = document.getElementById("fm338-flash-status");
const flashProgress = document.getElementById("fm338-flash-progress");
let flashing = false;
let firmwareImage = null;
const midiUnavailable = "USB-MIDI is unavailable on this page. Open the preview in Chrome or Edge.";
const hasMidi = () => typeof navigator.requestMIDIAccess === "function";

flashOpen.hidden = false;
flashOpen.addEventListener("click", () => {
  if (!firmwareImage && !hasMidi()) flashStatus.textContent = midiUnavailable;
  flashDialog.showModal();
});
flashDialog.addEventListener("cancel", (event) => {
  if (flashing) event.preventDefault();
});
window.addEventListener("beforeunload", (event) => {
  if (flashing) {
    event.preventDefault();
    event.returnValue = "";
  }
});

flashFile.addEventListener("change", async () => {
  const selected = flashFile.files[0];
  firmwareImage = null;
  flashInstall.disabled = true;
  flashProgress.hidden = true;
  flashStatus.textContent = selected ? "Checking firmware package…" : hasMidi() ? "" : midiUnavailable;
  if (!selected) return;
  try {
    const payload = new Uint8Array(await selected.arrayBuffer());
    if (selected !== flashFile.files[0]) return;
    if (productOf(payload) !== fm338Product || !new TextDecoder().decode(payload).includes("FELUCCA-LOADER-1"))
      throw new Error("Choose a built FM338 .fwsc package.");
    firmwareImage = logicalImage(payload);
    flashInstall.disabled = false;
    flashStatus.textContent = hasMidi() ? selected.name + " is ready." : midiUnavailable;
  } catch (error) {
    if (selected === flashFile.files[0]) flashStatus.textContent = error.message;
  }
});

flashInstall.addEventListener("click", async () => {
  if (flashing || !firmwareImage) return;
  if (!hasMidi()) {
    flashStatus.textContent = midiUnavailable;
    return;
  }
  flashing = flashInstall.disabled = flashClose.disabled = flashFile.disabled = true;
  flashProgress.removeAttribute("value");
  flashProgress.hidden = false;
  flashStatus.textContent = "Connecting over USB-MIDI…";
  try {
    const access = await navigator.requestMIDIAccess({ sysex: true });
    if (access.sysexEnabled === false)
      throw new Error("MIDI access was granted without SysEx. Allow SysEx in the browser’s site settings.");
    const updater = new Updater(access);
    const step = (phase, detail) => {
      const messages = {
        start: "FM-1 connected. Starting update…",
        verify: "Checking firmware with the FM-1…",
        loader: "Waiting for update mode…",
        write: `Writing firmware (${detail} blocks requested)… Keep USB connected.`,
        reboot: "Waiting for the FM-1 to restart…",
        done: "FM338 installed and verified.",
      };
      flashStatus.textContent = messages[phase];
    };
    const loader = await updater.find((id) => id.model === "ota-FM-1");
    if (loader) {
      loader.link.close();
      if (!(await updater.resume(firmwareImage, step, fm338Product)))
        throw new Error("Update stopped. Reconnect the FM-1 and press Install FM338 to retry.");
    } else {
      await updater.install(firmwareImage, fm338Product, step);
    }
    flashProgress.value = 1;
  } catch (error) {
    flashProgress.hidden = true;
    flashStatus.textContent = error.name === "NotAllowedError" || error.name === "SecurityError"
      ? "Allow MIDI access in your browser, then try again."
      : error.message;
  } finally {
    flashing = flashInstall.disabled = flashClose.disabled = flashFile.disabled = false;
  }
});
