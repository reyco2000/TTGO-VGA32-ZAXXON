# PlatformIO post-build script: package the firmware into dist/.
#
#   env ttgo-vga32         -> dist/standalone/zaxxon-ttgo-vga32.bin
#                             one image with bootloader + partitions + app,
#                             flash it at 0x0 (esptool, web flashers)
#   env ttgo-vga32-sdboot  -> dist/sdcard/ZAXXON/firmware.bin + version.txt
#                             copy the ZAXXON folder to the SD card root for
#                             ESP-WORKS/ESP32_Bootloader
#
# dist/ holds Sega ROM data (compiled in): it is in .gitignore, never commit it.
import os
import shutil
import subprocess
import time

Import("env")  # noqa: F821  (SCons global)

PROJECT = env.subst("$PROJECT_DIR")
DIST = os.path.join(PROJECT, "dist")


def version():
    try:
        v = subprocess.check_output(
            ["git", "describe", "--always", "--dirty"], cwd=PROJECT,
            stderr=subprocess.DEVNULL, text=True).strip()
    except Exception:
        v = "nogit"
    if v == "nogit" or v.endswith("-dirty"):
        # uncommitted build: make the version unique so the bootloader reflashes
        v += time.strftime("-%Y%m%d%H%M%S")
    return "Zaxxon_" + v


def standalone(source, target, env):
    out_dir = os.path.join(DIST, "standalone")
    os.makedirs(out_dir, exist_ok=True)
    out = os.path.join(out_dir, "zaxxon-ttgo-vga32.bin")
    esptool = os.path.join(
        env.PioPlatform().get_package_dir("tool-esptoolpy"), "esptool.py")
    images = []
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        images += [env.subst(offset), env.subst(path)]
    images += [env.subst("$ESP32_APP_OFFSET"), str(target[0])]
    cmd = [env.subst("$PYTHONEXE"), esptool, "--chip", "esp32", "merge_bin",
           "-o", out, "--flash_mode", "keep", "--flash_freq", "keep",
           "--flash_size", "4MB"] + images
    print("pio_dist: " + " ".join(cmd[2:]))
    subprocess.check_call(cmd)
    print("pio_dist: standalone image -> %s (flash at 0x0)" % out)


def sdcard(source, target, env):
    out_dir = os.path.join(DIST, "sdcard", "ZAXXON")
    os.makedirs(out_dir, exist_ok=True)
    shutil.copyfile(str(target[0]), os.path.join(out_dir, "firmware.bin"))
    v = version()
    with open(os.path.join(out_dir, "version.txt"), "w") as f:
        f.write(v + "\n")
    print("pio_dist: SD card app -> %s (%s)" % (out_dir, v))


if "sdboot" in env.subst("$PIOENV"):
    env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", sdcard)
else:
    env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", standalone)
