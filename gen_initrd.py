# Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
# Proprietary Software: MOP® Router OS.
# Contact: abdelhabibabatiou6@gmail.com | +212 712 72 60 81
import io
import os
import tarfile


ROOT = os.path.dirname(os.path.abspath(__file__))
FILES = {
    "hello.txt": (
        b"MOP Router headless initrd\r\n"
        b"VFS and USTAR archive online.\r\n"
    ),
    "docs/README.txt": b"MOP Router core image.\r\n",
    "cfg/system.conf": b"mode=router\r\nconsole=serial\r\n",
}
DIRS = ["docs/", "cfg/", "bin/"]

archive = io.BytesIO()
with tarfile.open(fileobj=archive, mode="w", format=tarfile.USTAR_FORMAT) as tar:
    for name in DIRS:
        entry = tarfile.TarInfo(name)
        entry.type = tarfile.DIRTYPE
        entry.mode = 0o755
        tar.addfile(entry)
    for name, data in FILES.items():
        entry = tarfile.TarInfo(name)
        entry.size = len(data)
        entry.mode = 0o644
        tar.addfile(entry, io.BytesIO(data))

with open(os.path.join(ROOT, "initrd.img"), "wb") as image:
    image.write(archive.getvalue())

print("initrd.img: %d bytes (minimal headless USTAR)" % len(archive.getvalue()))
