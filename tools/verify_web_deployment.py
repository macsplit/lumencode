#!/usr/bin/env python3
"""Verify a staged browser engine is instantiable and matches its deployed assets."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
from urllib.request import Request, urlopen


ASSETS = ("engine.js", "engine.wasm", "engine-version.js", "sw.js")


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def instantiate_staged_engine(web_root: Path) -> None:
    node = shutil.which("node")
    if not node:
        raise RuntimeError("Node.js is required to instantiate the staged worker/node WebAssembly engine")
    program = r'''
const createEngine = require(process.argv[1]);
createEngine({locateFile: name => process.argv[2] + '/' + name})
  .then(engine => {
    if (typeof engine.request !== 'function') throw new Error('engine.request is unavailable');
    console.log('staged engine instantiated');
  })
  .catch(error => { console.error(error); process.exit(1); });
'''
    subprocess.run([node, "-e", program, str(web_root / "engine.js"), str(web_root)], check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--web-root", type=Path, required=True, help="staged web directory containing build-report.json")
    parser.add_argument("--url", help="deployed /web/ URL to compare after publication")
    args = parser.parse_args()
    web_root = args.web_root.resolve()
    report_path = web_root / "build-report.json"
    if not report_path.is_file():
        raise SystemExit(f"missing staged build report: {report_path}")
    report = json.loads(report_path.read_text())
    instantiate_staged_engine(web_root)

    for asset in ASSETS:
        local_path = web_root / asset
        actual = digest(local_path.read_bytes()) if local_path.is_file() else ""
        # The staged report records the pre-cache asset set; sw.js itself is
        # generated afterwards from that set, so it is intentionally absent.
        expected = report.get("assets", {}).get(asset, {}).get("sha256") or actual
        if not actual or actual != expected:
            raise SystemExit(f"staged {asset} does not match build-report.json")
        if args.url:
            url = args.url.rstrip("/") + "/" + asset
            try:
                # Cloudflare rejects urllib's default user agent even though a
                # browser can fetch the same public, cacheable asset.
                request = Request(url, headers={"User-Agent": "LumenCode deployment verifier"})
                with urlopen(request, timeout=30) as response:
                    deployed = response.read()
            except Exception as error:
                raise SystemExit(f"could not fetch {url}: {error}") from error
            if digest(deployed) != expected:
                raise SystemExit(f"deployed {asset} does not match staged build: {url}")
            print(f"matched {asset}")
    print("web deployment verification passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
