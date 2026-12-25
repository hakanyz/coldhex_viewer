#!/usr/bin/env python3
"""Collects the register descriptions (SVD) of all Cortex-M chips in one file.

    python tools/build_chip_database.py docs/chips/chips.db [--local PACK_FOLDER]

The CMSIS pack index lists the device packs of all vendors. A pack is a zip
file; only its SVD files are fetched, not the whole pack. --local also reads
packs that are installed on this computer, for vendors that cannot be reached.
Finished packs are kept in a folder beside the output, so a second run only
fetches what is new.

The SVD files belong to the vendors and have their own licenses. Keep the result
for yourself: it is not part of the repository or of the published packages.

File format: the magic line, the length of the index (uint32, little endian),
the index, and the descriptions. Each of these parts can be read with
qUncompress(). The index is JSON:
    files: [[offset, length], ...]       offsets start after the index
    chips: [[name, vendor, file], ...]   sorted by name
"""

import argparse
import concurrent.futures
import hashlib
import io
import json
import pathlib
import pickle
import re
import struct
import sys
import urllib.request
import xml.etree.ElementTree as ET
import zipfile
import zlib

INDEX = "https://www.keil.com/pack/index.pidx"
MAGIC = b"ColdHexChips1\n"
WORKERS = 6

# Everything else in an SVD file is not used by the program.
KEPT = {
    "device", "name", "description", "size", "access", "readAction", "peripherals", "peripheral",
    "baseAddress", "registers", "register", "cluster", "addressOffset", "fields", "field",
    "bitOffset", "bitWidth", "lsb", "msb", "bitRange", "dim", "dimIncrement", "dimIndex",
    "enumeratedValues", "enumeratedValue", "value", "usage", "licenseText",
}


def fetch(url, start=None, end=None):
    headers = {"User-Agent": "Mozilla/5.0"}
    if start is not None:
        headers["Range"] = f"bytes={start}-{end}"
    last = None
    for _ in range(3):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=headers),
                                        timeout=30) as answer:
                if start is not None and answer.status != 206:
                    raise OSError("the server cannot send parts of a file")
                total = answer.headers.get("Content-Range", "/0").split("/")[-1]
                return answer.read(), int(total)
        except OSError as error:
            last = error
    raise last


class RemoteFile(io.RawIOBase):
    """A file on a server, read in parts. Keeps the end, where a zip has its index."""

    def __init__(self, url):
        self.url = url
        self.position = 0
        _, self.length = fetch(url, 0, 1)
        self.tail_start = max(self.length - 256 * 1024, 0)
        self.tail, _ = fetch(url, self.tail_start, self.length - 1)

    def seekable(self):
        return True

    def readable(self):
        return True

    def tell(self):
        return self.position

    def seek(self, offset, whence=0):
        self.position = offset + (0, self.position, self.length)[whence]
        return self.position

    def readinto(self, buffer):
        end = min(self.position + len(buffer), self.length)
        if end <= self.position:
            return 0
        if self.position >= self.tail_start:
            data = self.tail[self.position - self.tail_start:end - self.tail_start]
        else:
            data, _ = fetch(self.url, self.position, end - 1)
        buffer[:len(data)] = data
        self.position += len(data)
        return len(data)


def is_cortex_m(core):
    return core.startswith(("Cortex-M", "ARMV8M", "ARMV81M", "SC000", "SC300", "Star-MC"))


def devices(pdsc):
    """Yields (name, vendor, svd path) of each device. Settings of a family
    apply to all devices in it unless they are set again."""

    def visit(element, vendor, cores, svds):
        vendor = element.get("Dvendor", vendor)
        found = {p.get("Pname", ""): p.get("Dcore", "") for p in element.findall("processor")
                 if p.get("Dcore")}
        cores = {**cores, **found}
        found = {d.get("Pname", ""): d.get("svd") for d in element.findall("debug") if d.get("svd")}
        svds = {**svds, **found}
        for child in element:
            if child.tag in ("subFamily", "device", "variant"):
                yield from visit(child, vendor, cores, svds)
        name = element.get("Dvariant") or element.get("Dname")
        if element.tag not in ("device", "variant") or not name or "*" in name:
            return
        used = {core: svd for core, svd in svds.items()
                if is_cortex_m(cores.get(core) or next(iter(cores.values()), "Cortex-M"))}
        for core, svd in used.items():
            label = f"{name} ({core})" if len(set(used.values())) > 1 and core else name
            yield label, vendor.split(":")[0], svd.replace("\\", "/")

    for family in pdsc.iter("family"):
        yield from visit(family, family.get("Dvendor", ""), {}, {})


def parse(svd):
    """Some vendors start with empty lines, or forget to write & as &amp;."""
    svd = svd.lstrip()
    try:
        return ET.fromstring(svd)
    except ET.ParseError:
        svd = re.sub(rb"[\x00-\x08\x0b\x0c\x0e-\x1f]", b" ", svd)
        svd = re.sub(rb"&(?!(?:[a-zA-Z]+|#[0-9]+|#x[0-9a-fA-F]+);)", b"&amp;", svd)
        try:
            return ET.fromstring(svd)
        except ET.ParseError:
            # The encoding is not the one the file claims.
            text = svd.decode("utf-8", "replace")
            return ET.fromstring(re.sub(r"^<\?xml.*?\?>", "", text, flags=re.S))


def shorten(svd):
    """The XML without what the program does not use. Texts of bits and values take
    half of the space and are not shown."""

    def copy(element):
        result = ET.Element(element.tag)
        if element.get("derivedFrom"):
            result.set("derivedFrom", element.get("derivedFrom"))
        if element.text and element.text.strip():
            result.text = " ".join(element.text.split())
        kept = KEPT - {"description"} if element.tag in ("field", "enumeratedValue") else KEPT
        result.extend(copy(child) for child in element if child.tag in kept)
        return result

    return ET.tostring(copy(parse(svd)), encoding="utf-8")


def compressed(data):
    return struct.pack(">I", len(data)) + zlib.compress(data, 9)


def read_pack(name, pdsc_text, open_pack):
    """Returns the devices of a pack, the SVD files they need as (hash, compressed),
    and the problems."""
    wanted = list(devices(ET.fromstring(pdsc_text)))
    files, problems = {}, []
    if wanted:
        with open_pack() as pack:
            by_path = {n.replace("\\", "/").lower().lstrip("./"): n for n in pack.namelist()}
            for path in sorted({svd for _, _, svd in wanted}):
                try:
                    text = shorten(pack.read(by_path[path.lower().lstrip("./")]))
                    if b"<register" not in text:
                        raise ValueError("there are no registers in it")
                    files[path] = hashlib.sha256(text).digest(), compressed(text)
                except (KeyError, ET.ParseError, zipfile.BadZipFile, OSError, ValueError) as error:
                    problems.append(f"{name}: {path}: {error!r}")
    return wanted, files, problems


def remote_packs():
    """Yields (name with version, whether it is deprecated, address) of each pack."""
    for entry in ET.fromstring(fetch(INDEX)[0]).iter("pdsc"):
        name = f"{entry.get('vendor')}.{entry.get('name')}"
        yield (f"{name}.{entry.get('version')}", bool(entry.get("deprecated")),
               f"{entry.get('url').rstrip('/')}/{name}.pdsc")


class Folder:
    """An unpacked pack, used like a ZipFile."""

    def __init__(self, path):
        self.path = path

    def __enter__(self):
        return self

    def __exit__(self, *_):
        pass

    def namelist(self):
        return [p.relative_to(self.path).as_posix() for p in self.path.rglob("*.svd")]

    def read(self, name):
        return (self.path / name).read_bytes()


def local_packs(folder):
    for pdsc in sorted(pathlib.Path(folder).glob("*/*/*/*.pdsc")):
        yield f"{pdsc.stem}.local.{pdsc.parent.name}", False, str(pdsc)


def process(name, address, cache):
    """Runs in a process of its own, because reading XML takes most of the time."""
    try:
        return process_pack(name, address, cache)
    except Exception as error:  # one bad pack must not stop the others
        return [], {}, [f"{name}: {error!r}"]


def process_pack(name, address, cache):
    done = pathlib.Path(cache) / f"{name}.pickle"
    if done.exists():
        return pickle.loads(done.read_bytes())
    if address.startswith("http"):
        pdsc, _ = fetch(address)
        if b"svd=" in pdsc:
            url = f"{address[:address.rindex('/')]}/{name}.pack"
            result = read_pack(name, pdsc, lambda: zipfile.ZipFile(
                io.BufferedReader(RemoteFile(url), 64 * 1024)))
        else:
            result = [], {}, []
    else:
        path = pathlib.Path(address)
        result = read_pack(name, path.read_bytes(), lambda: Folder(path.parent))
    partial = done.with_suffix(".partial")
    partial.write_bytes(pickle.dumps(result))
    partial.replace(done)
    return result


def main():
    arguments = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    arguments.add_argument("output", type=pathlib.Path)
    arguments.add_argument("--local", metavar="PACK_FOLDER")
    arguments = arguments.parse_args()

    packs = list(remote_packs())
    if arguments.local:
        packs += local_packs(arguments.local)
    packs.sort(key=lambda pack: pack[1])  # those that are still maintained first
    cache = arguments.output.parent / "packs"
    cache.mkdir(parents=True, exist_ok=True)
    chips, contents, problems = {}, {}, []
    with concurrent.futures.ProcessPoolExecutor(WORKERS) as pool:
        jobs = [pool.submit(process, name, address, str(cache)) for name, _, address in packs]
        for number, job in enumerate(jobs):
            jobs[number] = None  # frees the result
            if number % 50 == 0:
                print(f"{number} of {len(packs)} packs, {len(chips)} chips", flush=True)
            wanted, files, missing = job.result()
            problems += missing
            for chip, vendor, svd in wanted:
                if svd in files and chip.upper() not in chips:
                    digest, content = files[svd]
                    contents[digest] = content
                    chips[chip.upper()] = (chip, vendor, digest)

    used = sorted({digest for _, _, digest in chips.values()})
    blobs = [contents[digest] for digest in used]
    offsets, position = [], 0
    for blob in blobs:
        offsets.append([position, len(blob)])
        position += len(blob)
    number_of = {digest: number for number, digest in enumerate(used)}
    index = compressed(json.dumps({
        "files": offsets,
        "chips": [[chip, vendor, number_of[digest]]
                  for _, (chip, vendor, digest) in sorted(chips.items())],
    }, separators=(",", ":")).encode())
    arguments.output.parent.mkdir(parents=True, exist_ok=True)
    with open(arguments.output, "wb") as file:
        file.write(MAGIC + struct.pack("<I", len(index)) + index)
        file.writelines(blobs)

    print(f"{len(chips)} chips, {len(used)} descriptions, "
          f"{arguments.output.stat().st_size / 1e6:.1f} MB")
    report = arguments.output.with_suffix(".log")
    report.write_text("\n".join(problems) + "\n", encoding="utf-8")
    print(f"{len(problems)} problems, see {report}")
    return 0 if chips else 1


if __name__ == "__main__":
    sys.exit(main())
