// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later

// FIPS 180-4 SHA-256, fed in bounded chunks so large game files stay out of memory.
const rounds = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);
const rotate = (word, count) => (word >>> count) | (word << (32 - count));

class Sha256 {
  constructor() {
    this.state = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
    this.words = new Uint32Array(64);
    this.tail = new Uint8Array(64);
    this.length = 0;
    this.held = 0;
  }

  compress(bytes, offset) {
    const w = this.words;
    for (let i = 0; i < 16; ++i) {
      const start = offset + i * 4;
      w[i] = (bytes[start] << 24) | (bytes[start + 1] << 16) |
        (bytes[start + 2] << 8) | bytes[start + 3];
    }
    for (let i = 16; i < 64; ++i) {
      const low = w[i - 15], high = w[i - 2];
      w[i] = w[i - 16] + (rotate(low, 7) ^ rotate(low, 18) ^ (low >>> 3)) + w[i - 7] +
        (rotate(high, 17) ^ rotate(high, 19) ^ (high >>> 10));
    }
    let [a, b, c, d, e, f, g, h] = this.state;
    for (let i = 0; i < 64; ++i) {
      const first = h + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) +
        ((e & f) ^ (~e & g)) + rounds[i] + w[i];
      const second = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      h = g; g = f; f = e; e = (d + first) | 0;
      d = c; c = b; b = a; a = (first + second) | 0;
    }
    [a, b, c, d, e, f, g, h].forEach((word, i) => { this.state[i] += word; });
  }

  update(bytes) {
    this.length += bytes.length;
    let offset = 0;
    if (this.held > 0) {
      offset = Math.min(64 - this.held, bytes.length);
      this.tail.set(bytes.subarray(0, offset), this.held);
      this.held += offset;
      if (this.held < 64) return;
      this.compress(this.tail, 0);
    }
    while (offset + 64 <= bytes.length) {
      this.compress(bytes, offset);
      offset += 64;
    }
    this.held = bytes.length - offset;
    this.tail.set(bytes.subarray(offset), 0);
  }

  finish() {
    const padding = new Uint8Array(this.held < 56 ? 64 : 128);
    padding.set(this.tail.subarray(0, this.held));
    padding[this.held] = 0x80;
    const end = new DataView(padding.buffer);
    end.setUint32(padding.length - 8, Math.floor(this.length / 0x20000000));
    end.setUint32(padding.length - 4, (this.length * 8) >>> 0);
    this.compress(padding, 0);
    if (padding.length === 128) this.compress(padding, 64);
    return Array.from(this.state, word => word.toString(16).padStart(8, "0")).join("");
  }
}

async function startPage() {
  const find = id => document.getElementById(id);
  const pair = find("pair"), transfer = find("transfer"), currentFile = find("game");
  const status = find("status"), progress = find("progress"), send = find("send"), stop = find("stop");
  let pairingCode = "", session = null, current = null;
  const response = async (path, { method = "GET", body, type, offset, signal } = {}) => {
    const headers = { Authorization: "Bearer " + pairingCode };
    if (type) headers["Content-Type"] = type;
    if (offset !== undefined) headers["Upload-Offset"] = String(offset);
    const reply = await fetch(path, { method, body, headers, credentials: "omit", cache: "no-store",
                                      redirect: "error", signal });
    if (!reply.ok) {
      const error = await reply.json().catch(() => null);
      throw new Error(error?.message || "Transfer request failed.");
    }
    return reply;
  };
  const request = async (path, options) => (await response(path, options)).json();
  const showDownloads = files => {
    const list = find("download-files"), downloadStatus = find("download-status");
    list.replaceChildren();
    for (const file of files) {
      const button = document.createElement("button");
      button.type = "button";
      button.className = "secondary";
      button.textContent = file.label;
      button.addEventListener("click", async () => {
        button.disabled = true;
        downloadStatus.textContent = "Downloading…";
        try {
          const reply = await response("/v1/download/" + file.id);
          const url = URL.createObjectURL(await reply.blob());
          const link = document.createElement("a");
          link.href = url;
          link.download = file.name;
          document.body.append(link);
          link.click();
          link.remove();
          setTimeout(() => URL.revokeObjectURL(url), 30000);
          downloadStatus.textContent = "Download started.";
        } catch (error) {
          downloadStatus.textContent = error.message;
        } finally {
          button.disabled = false;
        }
      });
      list.append(button);
    }
    find("downloads").hidden = files.length === 0;
  };
  const connect = async code => {
    pairingCode = code;
    status.textContent = "Connecting…";
    try {
      session = await request("/v1/session");
      pair.hidden = true;
      transfer.hidden = !session.accept_uploads && !session.accept_save_import;
      find("title").textContent = session.accept_save_import ? "Send a save backup" :
        session.accept_uploads ? "Send a game" : "Download a save";
      find("file-label").textContent = session.accept_save_import ? "Save backup (.nsbackup)" : "Game file";
      send.textContent = session.accept_save_import ? "Send backup" : "Send game";
      find("destination").textContent = session.accept_uploads ? "Destination · " + session.system : session.game;
      currentFile.accept = session.extensions.join(",");
      showDownloads(session.downloads || []);
      status.textContent = "";
    } catch (error) {
      pairingCode = "";
      status.textContent = error.message;
    }
  };
  pair.addEventListener("submit", event => {
    event.preventDefault();
    connect(find("code").value.trim());
  });
  stop.addEventListener("click", () => { if (current) current.abort(); });
  let checkedFile = null;
  let checkedIdentity = null;
  transfer.addEventListener("submit", async event => {
    event.preventDefault();
    const file = currentFile.files[0];
    if (current || !file || (!session?.accept_uploads && !session?.accept_save_import)) return;
    const save = session.accept_save_import;
    const label = save ? "backup" : "game";
    if (file.size <= 0 || file.size > session.max_bytes) {
      status.textContent = save ? "Select a .nsbackup file within the save transfer limit." :
        "Select a game file within this folder’s transfer limit.";
      return;
    }
    const controller = new AbortController(), { signal } = controller;
    current = controller;
    send.disabled = currentFile.disabled = true;
    stop.disabled = false;
    progress.value = 0;
    try {
      if (checkedFile !== file) {
        status.textContent = "Checking the file…";
        const hash = new Sha256();
        const chunkSize = session.chunk_bytes;
        for (let offset = 0; offset < file.size; offset += chunkSize) {
          const chunk = await file.slice(offset, offset + chunkSize).arrayBuffer();
          signal.throwIfAborted();
          hash.update(new Uint8Array(chunk));
          progress.value = Math.min(offset + chunk.byteLength, file.size) / file.size;
        }
        const sha256 = hash.finish();
        const identity = new Sha256();
        identity.update(new TextEncoder().encode(file.name + "\0" + sha256));
        checkedIdentity = { sha256, id: identity.finish().slice(0, 32) };
        checkedFile = file;
      }
      const { sha256, id } = checkedIdentity;
      const base = "/v1/transfer/" + id;
      let state = await request(base + "/begin", {
        method: "POST", type: "application/json", body: JSON.stringify({ name: file.name, size: file.size, sha256 }), signal,
      });
      let offset = state.offset;
      progress.value = offset / file.size;
      if (!state.complete) {
        while (offset < file.size) {
          status.textContent = "Sending " + label + (offset ? " · " + Math.floor(100 * offset / file.size) + "%" : "…");
          const part = file.slice(offset, offset + session.chunk_bytes);
          state = await request(base + "/append", {
            method: "POST", type: "application/octet-stream", body: part, offset, signal,
          });
          if (state.offset !== offset + part.size) throw new Error("The receiver returned an unexpected transfer position.");
          offset = state.offset;
          progress.value = offset / file.size;
        }
        status.textContent = save ? "Verifying the backup…" : "Verifying the saved file…";
        state = await request(base + "/finish", { method: "POST", signal });
      }
      if (!state.complete || state.offset !== file.size) throw new Error("The receiver has not verified this file.");
      progress.value = 1;
      status.textContent = save ? "Backup verified. Confirm the import on Nightshade." : "Game received and verified.";
    } catch (error) {
      status.textContent = signal.aborted ? "Paused. Select " + send.textContent + " to resume." :
        error.message + " Select " + send.textContent + " to retry.";
    } finally {
      current = null;
      send.disabled = currentFile.disabled = false;
      stop.disabled = true;
    }
  });
  const fragment = location.hash.slice(1);
  if (/^[0-9a-f]{64}$/.test(fragment)) {
    history.replaceState(null, "", location.pathname);
    await connect(fragment);
  }
}
if (typeof document !== "undefined") startPage();
