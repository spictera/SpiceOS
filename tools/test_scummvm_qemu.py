#!/usr/bin/env python3
"""Boot a disposable SpiceFS disk and detect the official Lure freeware data."""
import argparse
from contextlib import nullcontext
import hashlib
from pathlib import Path
import subprocess
import tempfile
import time
from zipfile import ZipFile

from install_workbench import FLAG_USED, install_entries, load_directory
from test_lvgl_qemu import ROOT, wait_for

DATA_HASH = "f3178245a1483da1168c3a11e70b65d33c389f1f5df63d4f3a356886c1890108"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_archive", type=Path)
    parser.add_argument("--qemu", required=True, type=Path)
    parser.add_argument("--output", type=Path, help="Keep the test image and logs in this new directory")
    parser.add_argument("--game", action="store_true", help="Double-click LureGame and verify game rendering")
    args = parser.parse_args()
    with args.game_archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != DATA_HASH:
            parser.error("Expected the official English Lure 1.1 freeware archive")

    program = "LureGame" if args.game else "ScummVM"
    entries = [("Workbench", (ROOT / "workbench.bin").read_bytes()),
               (program, (ROOT / "build/scummvm" / program).read_bytes()), ("Lure", None)]
    if args.game:
        entries.append(("Lure/lure.dat", (ROOT / "build/scummvm/source/dists/engine-data/lure.dat").read_bytes()))
    with ZipFile(args.game_archive) as game:
        entries.extend((f"Lure/disk{n}.vga", game.read(f"lure/Disk{n}.vga")) for n in range(1, 5))
        entries.append(("Lure/LICENSE.txt", game.read("lure/LICENSE.txt")))

    if args.output:
        args.output.mkdir(parents=True)
    destination = nullcontext(args.output) if args.output else tempfile.TemporaryDirectory(prefix="scummvm-qemu-")
    with destination as work:
        work = Path(work)
        disk, serial = work / "disk.img", work / "serial.log"
        with disk.open("wb") as stream:
            stream.truncate(32 * 1024 * 1024)
        install_entries(disk, entries)
        command = [str(args.qemu.resolve()), "-M", "virt", "-m", "1G", "-smp", "2",
                   "-accel", "tcg,thread=single", "-cpu", "any", "-display", "none",
                   "-monitor", "stdio", "-serial", f"file:{serial}", "-bios", "none",
                   "-kernel", str(ROOT / "kernel.elf"), "-global", "virtio-mmio.force-legacy=false",
                   "-drive", f"if=none,id=disk0,format=raw,file={disk}",
                   "-device", "virtio-blk-device,drive=disk0", "-device", "virtio-keyboard-device",
                   "-device", "virtio-gpu-device,xres=640,yres=480", "-device", "virtio-mouse-device"]
        if args.game:
            command += ["-audiodev", f"wav,id=lure,path={work.resolve() / 'lure.wav'},out.frequency=44100,out.channels=2",
                        "-device", "AC97,audiodev=lure"]
        with (work / "monitor.log").open("w") as monitor, subprocess.Popen(
                command, stdin=subprocess.PIPE, stdout=monitor, stderr=monitor, text=True) as qemu:
            def log():
                return serial.read_text(errors="replace") if serial.exists() else ""

            def detected():
                output = log()
                if "TRAP  task=" in output:
                    raise AssertionError("Guest trapped while running ScummVM")
                return next((line for line in output.splitlines()
                             if line.startswith("lure:lure ") and "Lure of the Temptress" in line), "")

            def hmp(command):
                qemu.stdin.write(command + "\n")
                qemu.stdin.flush()

            try:
                wait_for(lambda: "Workbench: LVGL first frame presented" in log(), "Workbench", timeout=60)
                if args.game:
                    wait_for(lambda: "Workbench: directory /" in log(), "root drawer")
                    hmp("mouse_move -70 -95")
                    time.sleep(2)
                    for _ in range(2):
                        hmp("mouse_button 1")
                        time.sleep(.08)
                        hmp("mouse_button 0")
                        time.sleep(.08)

                    def game_frame():
                        output = log()
                        if "TRAP  task=" in output:
                            raise AssertionError("Guest trapped while starting Lure")
                        return "LureGame: first frame" in output

                    wait_for(game_frame, "Lure game canvas", timeout=90)
                    audio = work / "lure.wav"
                    wait_for(lambda: audio.exists() and any(audio.read_bytes()[44:]),
                             "audible PCM during the Lure intro", timeout=120)
                    hmp("mouse_move 40 55")
                    time.sleep(.5)
                    hmp("mouse_button 1")
                    time.sleep(.25)
                    hmp("mouse_button 0")
                    for _ in range(24):
                        if "TRAP  task=" in log():
                            raise AssertionError("Guest trapped before reaching the first room")
                        if "LureGame: room ready" in log():
                            break
                        hmp("sendkey esc 100")
                        time.sleep(2)
                    assert "LureGame: room ready" in log(), "Lure did not reach gameplay"
                    time.sleep(2)
                    def title_region(name, top=72,bottom=91):
                        screenshot = work.resolve() / name
                        hmp(f"screendump {screenshot}")
                        wait_for(lambda: screenshot.exists() and screenshot.stat().st_size >= 640*480*3,
                                 name)
                        pixels = screenshot.read_bytes().split(b"\n", 3)[3]
                        return b"".join(pixels[(y*640+130)*3:(y*640+400)*3]
                                        for y in range(top,bottom))

                    def click(dx, dy):
                        hmp(f"mouse_move {dx} {dy}")
                        time.sleep(.5)
                        hmp("mouse_button 1")
                        time.sleep(.2)
                        hmp("mouse_button 0")
                        time.sleep(1)

                    title = title_region("lure.ppm")
                    click(273,165)  # Fullscreen button.
                    top = title_region("lure-fullscreen.ppm",5,15)
                    assert not any(top), "Fullscreen did not cover Workbench"
                    hmp("sendkey esc 100")
                    time.sleep(2)
                    assert title_region("lure-windowed.ppm") == title, "Escape did not leave fullscreen"
                    click(52,-285)
                    assert title_region("lure-minimized.ppm") != title, "Minimize left the Lure window visible"
                    click(-405,294)
                    assert title_region("lure-restored.ppm") == title, "Restore did not bring back the Lure window"
                    assert log().count("LureGame: room ready") == 1, "Restore restarted Lure"
                    assert "TRAP  task=" not in log(), log()
                    print("PASS: Lure gameplay, nonzero PCM, fullscreen, Escape, minimize and restore")
                    return
                hmp("mouse_move -170 -226")
                time.sleep(2)
                hmp("mouse_button 1")
                time.sleep(.25)
                hmp("mouse_button 0")
                time.sleep(2)
                for key in ("r u n spc slash shift-s c u m m shift-v shift-m spc minus minus d e t e c t spc "
                            "minus minus p a t h equal slash shift-l u r e ret").split():
                    hmp("sendkey " + key + " 30")
                    time.sleep(.10)
                wait_for(detected, "ScummVM Lure detection", timeout=60)
                assert "Couldn't save file scummvm.ini" not in log(), log()
                print(detected())
            except Exception:
                print(log())
                raise
            finally:
                qemu.terminate()
                qemu.wait(timeout=10)
        _, _, _, _, files = load_directory(disk)
        names = {entry["name"] for entry in files if entry["flags"] & FLAG_USED}
        assert "scummvm.ini" in names, "ScummVM did not create its configuration"
        assert "scummvm.ini.tmp" not in names
        print("PASS: native CHERI ScummVM detected Lure and saved scummvm.ini on SpiceFS")


if __name__ == "__main__":
    main()
