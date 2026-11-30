# PlatformIO extra script: stamp the firmware version and build variant.
#
# FIRMWARE_VERSION comes from the FW_VERSION environment variable (set by the release
# workflow from the git tag, e.g. v4.2.0 -> 4.2.0), otherwise from `git describe`,
# otherwise "dev". The variant name (e.g. "std", "nodiv") selects which release asset
# the clock downloads when it updates itself.
import os
import subprocess

Import("env")

version = os.environ.get("FW_VERSION", "").strip()
if not version:
    try:
        version = subprocess.check_output(
            ["git", "describe", "--tags", "--always", "--dirty"],
            cwd=env.subst("$PROJECT_DIR"), stderr=subprocess.DEVNULL).decode().strip()
    except Exception:
        version = "dev"
if version.startswith("v"):
    version = version[1:]

variant = env.GetProjectOption("custom_fw_variant", "std")

env.Append(CPPDEFINES=[
    ("FIRMWARE_VERSION", env.StringifyMacro(version)),
    ("FIRMWARE_VARIANT", env.StringifyMacro(variant)),
])
print("TrueTick firmware %s (%s)" % (version, variant))
