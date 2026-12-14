"""Identify model resources through the running local capture player's read-only handle."""
import argparse
import ctypes as C
from ctypes import wintypes as W
import json
from pathlib import Path
import re
import struct
import sys
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from capture import read_capture


class ProcessReader:
    def __init__(self, pid, executable):
        kernel = C.WinDLL("kernel32", use_last_error=True)
        kernel.OpenProcess.argtypes = (W.DWORD, W.BOOL, W.DWORD)
        kernel.OpenProcess.restype = W.HANDLE
        kernel.CloseHandle.argtypes = (W.HANDLE,)
        kernel.QueryFullProcessImageNameW.argtypes = (W.HANDLE, W.DWORD, W.LPWSTR, C.POINTER(W.DWORD))
        kernel.ReadProcessMemory.argtypes = (W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.POINTER(C.c_size_t))
        kernel.ReadProcessMemory.restype = W.BOOL
        self.kernel = kernel
        self.handle = kernel.OpenProcess(0x1010, False, pid)
        if not self.handle:
            raise C.WinError(C.get_last_error())
        self.cache = {}
        try:
            filename = C.create_unicode_buffer(32768)
            size = W.DWORD(len(filename))
            if not kernel.QueryFullProcessImageNameW(self.handle, 0, filename, C.byref(size)):
                raise C.WinError(C.get_last_error())
            if Path(filename.value).resolve() != executable.resolve():
                raise ValueError(f"PID {pid} is not the supplied capture player")
        except BaseException:
            self.close()
            raise

    def close(self):
        self.kernel.CloseHandle(self.handle)

    def peek(self, address, size=96):
        if not 0x10000000 <= address < 0x8000000000:
            return b""
        key = address, size
        if key not in self.cache:
            out = C.create_string_buffer(size)
            count = C.c_size_t()
            ok = self.kernel.ReadProcessMemory(self.handle, address, out, size, C.byref(count))
            self.cache[key] = out.raw if ok and count.value == size else b""
        return self.cache[key]


def name_at(peek, pointer):
    blob = peek(pointer)
    if not blob:
        return ""
    size = int.from_bytes(blob[:2], "little")
    if 0 < size <= 92 and blob[2 + size] == 0:
        candidate = blob[2:2 + size]
    else:
        candidate = blob.split(b"\0", 1)[0]
    return candidate.decode("ascii") if re.fullmatch(rb"[A-Za-z0-9_.:/-]{1,92}", candidate) else ""


def refs(blob):
    return (word[0] for word in struct.iter_unpack("<Q", blob))


def identify(peek, model, resource):
    blobs = {resource: peek(resource), model: peek(model)}
    paths = {resource: ('resource', ()), model: ('model', ())}
    for _ in range(2):
        discovered = {}
        for address, blob in blobs.items():
            base, offsets = paths[address]
            for slot, pointer in enumerate(refs(blob)):
                if pointer not in blobs and pointer not in discovered and (data := peek(pointer)):
                    discovered[pointer] = data
                    paths[pointer] = (base, (*offsets, 8 * slot))
        blobs.update(discovered)
    records = []
    for address, blob in blobs.items():
        magic = blob[:4]
        if magic not in (b"FRES", b"FMDL", b"FSHP", b"FMAT"):
            continue
        record = dict(address=hex(address), kind=magic.decode(), name="")
        if magic != b"FRES":
            record["name"] = name_at(peek, int.from_bytes(blob[8:16], "little"))
        if magic == b"FSHP":
            record.update(material_index=int.from_bytes(blob[82:84], "little"), mesh_count=blob[91])
            mesh = peek(int.from_bytes(blob[24:32], "little"), 56)
            if mesh:
                record.update(index_format=int.from_bytes(mesh[40:44], "little"),
                              index_count=int.from_bytes(mesh[44:48], "little"))
        records.append(record)
    if records:
        return dict(records=records)
    names = {}
    for address, blob in blobs.items():
        base, offsets = paths[address]
        for slot, pointer in enumerate(refs(blob)):
            label = name_at(peek, pointer)
            if len(label) >= 5:
                names.setdefault(label, dict(base=base, offsets=(*offsets, 8 * slot)))
    candidates = sorted(names)[:20]
    return dict(magic=peek(resource)[:8].hex(), candidates=candidates,
                paths={name: names[name] for name in candidates})


def resolve(capture, peek):
    models = {}
    for row in capture.rows:
        if row.kind == 1:
            model, resource = row.fields[2:4]
            if resource:
                models.setdefault(resource, model)
    return {hex(resource): identify(peek, model, resource) for resource, model in models.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", required=True, type=int)
    parser.add_argument("--player", required=True, type=Path)
    parser.add_argument("--capture", required=True, type=Path)
    parser.add_argument("--timeout", type=float, default=180)
    args = parser.parse_args()
    reader = ProcessReader(args.pid, args.player)
    try:
        deadline = time.monotonic() + args.timeout
        partial = args.capture.with_name(args.capture.name + ".partial")
        pending = [partial, args.capture]
        while time.monotonic() < deadline:
            for path in pending[:]:
                try:
                    capture = read_capture(path)
                except (OSError, ValueError):
                    continue
                identities = resolve(capture, reader.peek)
                output = path.with_name(path.name + ".identity.json")
                output.write_text(json.dumps(identities, indent=2), encoding="utf-8")
                if path == args.capture:
                    return
                pending.remove(path)
            time.sleep(0.04)
        raise TimeoutError(f"No complete capture at {args.capture}")
    finally:
        reader.close()


if __name__ == "__main__":
    main()
