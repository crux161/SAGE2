#!/usr/bin/env python3
"""Install the pinned macOS MoltenVK distribution locally, never into system paths."""
import hashlib,json,platform,tarfile,tempfile,urllib.request
from pathlib import Path
root=Path(__file__).resolve().parents[1]
if platform.system()!='Darwin':raise SystemExit('MoltenVK setup is for macOS; install a native Vulkan SDK/driver on other hosts')
pin=json.loads((root/'sdk/vulkan-macos.json').read_text());destination=root/'.cache/vulkan'
manifest=destination/'MoltenVK/MoltenVK/dynamic/dylib/macOS/MoltenVK_icd.json'
if manifest.exists():print('MoltenVK already present:',manifest);raise SystemExit(0)
destination.mkdir(parents=True,exist_ok=True)
with tempfile.TemporaryDirectory(prefix='sage2-mvk-') as tmp:
 archive=Path(tmp)/'MoltenVK-macos.tar';urllib.request.urlretrieve(pin['archive'],archive)
 with archive.open('rb') as f:
  if hashlib.file_digest(f,'sha256').hexdigest()!=pin['sha256']:raise SystemExit('MoltenVK archive checksum mismatch')
 with tarfile.open(archive) as package:package.extractall(destination,filter='data')
print('Installed verified',pin['version'],manifest)
