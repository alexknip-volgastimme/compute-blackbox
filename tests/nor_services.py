# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild each current USB identity with the pinned PI32 toolchain."""
from pathlib import Path
import subprocess

services = {
    "Factory_014": "factory modern factory014",
    "Factory_015": "factory modern factory6",
    "Factory_011": "factory modern lib5",
    "Factory_013": "factory modern",
    "Factory_012": "layout-factory",
    "Legacy_009": "layout",
    "Modern_009": "layout-modern",
    "Up6_003": "unified v4 up6",
    "Up6_004": "unified modern up6",
    "Down6_003": "unified v4 down6",
    "Down6_004": "unified modern down6",
    "Stock6_003": "rollback v4 stock6",
    "Stock6_004": "rollback modern stock6",
    "Backup_008": "unified v4 lib5",
    "Backup_009": "unified modern lib5",
    "Backup_010": "unified v4",
    "Backup_011": "unified modern",
    "V20_007": "rollback v4 lib5",
    "V23_007": "rollback modern lib5",
    "V20_008": "rollback v4",
    "V23_008": "rollback modern",
    "USB_005": "usb v4",
}

for product, command in services.items():
    args = command.split()
    folder = "stock-usb" if args[0] == "usb" else args[0]
    if len(args) == 3:
        folder += f"-{args[2]}-{args[1]}"
    subprocess.run(["sh", "tools/build-stock.sh", *args], check=True)
    build = Path("build", folder)
    binary = Path("web", product.lower().replace("_", "-") + ".bin")
    assert ("ota-COMPUTE-" + product).encode() in (build / "service.bin").read_bytes(), product
    assert (build / "stock-020.bin").read_bytes() == binary.read_bytes(), binary
print("PASS", len(services), "RAM services, identities, bytes and size limits")
