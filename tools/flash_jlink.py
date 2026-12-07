#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""Flash a like_as ELF through the installed SEGGER J-Link GDB server."""

import argparse
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GDB = r"C:\app\GCC\10.3.1\bin\arm-none-eabi-gdb.exe"
JLINK_DIR = r"C:\app\Jlink\JLink_V812e"
SERVER = os.path.join(JLINK_DIR, "JLinkGDBServerCL.exe")


def main():
	parser = argparse.ArgumentParser(description=__doc__)
	parser.add_argument("--elf", default=os.path.join(ROOT, "build", "nt", "CM4GCC", "App", "App.exe"))
	parser.add_argument("--run", action="store_true", help="reset and run after programming")
	parser.add_argument("--device", default="CVM0146")
	args = parser.parse_args()
	elf = os.path.abspath(args.elf)
	if not os.path.isfile(elf):
		parser.error("ELF not found: %s" % elf)
	for tool in (GDB, SERVER):
		if not os.path.isfile(tool):
			parser.error("required tool not found: %s" % tool)

	port = 50000
	server_args = [SERVER, "-device", args.device, "-if", "JTAG", "-speed", "4000",
				   "-port", str(port), "-swoport", str(port + 1), "-telnetport", str(port + 2),
				   "-jtagconf", "-1,-1", "-nogui", "-singlerun"]
	print("[flash] Starting J-Link GDB Server for %s..." % args.device, flush=True)
	proc = subprocess.Popen(server_args, cwd=JLINK_DIR,
							stdout=None, stderr=None,
							stdin=subprocess.DEVNULL)
	try:
		print("[flash] Connecting to probe and target (usually 10-20 seconds)...", flush=True)
		# Do not probe the port with a dummy TCP connection: in single-run mode
		# that can consume the server's only GDB client slot.
		deadline = time.time() + 30
		while time.time() < deadline:
			if proc.poll() is not None:
				raise RuntimeError("J-Link GDB Server exited with code %s" % proc.returncode)
			time.sleep(0.5)
			# J-Link startup can take several seconds while it scans the JTAG chain.
			if time.time() > deadline - 10:
				break

		commands = ["file %s" % elf.replace("\\", "/"),
					"target remote 127.0.0.1:%d" % port,
					"load"]
		if args.run:
			commands += ["monitor reset", "monitor go"]
		commands += ["quit"]
		print("[flash] Probe ready; GDB is programming %s. Please wait..." % os.path.basename(elf), flush=True)
		result = subprocess.run([GDB, "-q", "-batch"] + sum((["-ex", c] for c in commands), []),
							cwd=ROOT, capture_output=True, text=True, timeout=240,
							stdin=subprocess.DEVNULL)
		if result.stdout:
			sys.stdout.write(result.stdout)
		if result.stderr:
			sys.stderr.write(result.stderr)
		if result.returncode or "Loading section" not in result.stdout or "Transfer rate:" not in result.stdout:
			return result.returncode or 1
		print("[flash] Flash completed: %s" % elf, flush=True)
		return 0
	finally:
		if proc.poll() is None:
			proc.terminate()
			try:
				proc.wait(timeout=5)
			except subprocess.TimeoutExpired:
				proc.kill()


if __name__ == "__main__":
	try:
		sys.exit(main())
	except Exception as exc:
		print("flash_jlink: %s" % exc, file=sys.stderr)
		sys.exit(1)
