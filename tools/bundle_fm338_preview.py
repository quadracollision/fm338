#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Bundle the FM338 simulator as one HTML file for local browser playback."""
from base64 import b64encode
import json
import re
from pathlib import Path
import sys


def bundle(folder, destination):
    page = (folder / "index.html").read_text()
    worklet = (folder / "worklet.js").read_text()
    wasm = b64encode((folder / "felucca.wasm").read_bytes()).decode("ascii")
    font = b64encode((folder / "fonts" / "DotGothic16-subset.woff").read_bytes()).decode("ascii")
    worklet_literal = json.dumps(worklet).replace('<', r'\u003c')
    preload = (
        f'const FM338_WASM = "{wasm}";\n'
        f"const FM338_WORKLET = {worklet_literal};\n"
    )
    page = page.replace('import { midiKnob, KNOB_MODES } from "./worklet.js";',
                        preload + worklet.replace("export ", "").replace("</script", r"<\/script"))
    page = page.replace('fetch("felucca.wasm").then((r) => { if (!r.ok) throw new Error(`felucca.wasm: ${r.status}`); return r.arrayBuffer(); })',
                        'Promise.resolve(Uint8Array.from(atob(FM338_WASM), (c) => c.charCodeAt(0)).buffer)')
    page = page.replace('ac.audioWorklet.addModule("worklet.js")', 'loadLocalWorklet(ac)')
    page = page.replace('async function switchOn()', '''async function loadLocalWorklet(ac) {
  const url = URL.createObjectURL(new Blob([FM338_WORKLET], { type: "text/javascript" }));
  try { await ac.audioWorklet.addModule(url); }
  finally { URL.revokeObjectURL(url); }
}
async function switchOn()''')
    page = page.replace("fonts/DotGothic16-subset.woff", f"data:font/woff;base64,{font}")
    page = page.replace('href="fonts/OFL.txt"', 'href="https://openfontlicense.org/open-font-license-official-text/"')
    flash = "\n".join((folder / name).read_text() for name in ("fm1pkg.js", "fm1ota.js", "fm338_flash.js"))
    flash = re.sub(r"^(?:import .*;\n|export )", "", flash, flags=re.MULTILINE)
    page = page.replace('<script type="module" src="fm338_flash.js"></script>',
                        '<script type="module">\n' + flash.replace("</script", r"<\/script") + '</script>')
    destination.write_text(page)


if __name__ == "__main__":
    bundle(Path(sys.argv[1]), Path(sys.argv[2]))
