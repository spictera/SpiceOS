#!/usr/bin/env python3
"""Install the Workbench program into a SpiceFS v2/v3 disk image."""

from contextlib import contextmanager
import fcntl
import os
from pathlib import Path
import struct
import sys
import tempfile

DISK_MAGIC = b"SASOSFS\0"  # Stable on-disk signature for SpiceFS.
SECTOR = 512
DIRECTORY_SECTORS = 12
DIRECTORY_BYTES = DIRECTORY_SECTORS * SECTOR
DATA_START = 25
DIRECTORY0 = 1
DIRECTORY1 = 13
MAX_PATH = 255
ENTRY_SIZE = 280
FLAG_USED = 1
FLAG_DIRECTORY = 2
METADATA_BYTES = 544
METADATA_SECTORS = 2
OWNER_ID = 1001
GROUP_ID = 100
GROUP_PERMISSIONS = 0x0F


def checksum(blob, offset):
    data = bytearray(blob)
    data[offset:offset + 4] = b"\0\0\0\0"
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def pack_superblock(sector_count):
    blob = bytearray(SECTOR)
    blob[0:8] = DISK_MAGIC
    struct.pack_into("<IIQQQQQ", blob, 8, 3, SECTOR, sector_count,
                     DIRECTORY0, DIRECTORY1, DIRECTORY_SECTORS, DATA_START)
    struct.pack_into("<I", blob, 56, checksum(blob, 56))
    return blob


def empty_directory(generation):
    blob = bytearray(DIRECTORY_BYTES)
    blob[0:8] = b"SASDIR1\0"
    struct.pack_into("<QII", blob, 8, generation, 3, 0)
    struct.pack_into("<I", blob, 20, checksum(blob, 20))
    return blob


def directory_valid(blob, sector_count, layout=None):
    if layout is None:
        layout = (DIRECTORY0, DIRECTORY1, DIRECTORY_SECTORS, DATA_START)
    a, b, catalog_sectors, data_start = layout
    directory_bytes = catalog_sectors * SECTOR
    capacity = (directory_bytes - 24) // ENTRY_SIZE
    if len(blob) != directory_bytes or blob[0:8] != b"SASDIR1\0":
        return False
    generation, version, stored = struct.unpack_from("<QII", blob, 8)
    if version not in (2,3) or stored != checksum(blob, 20):
        return False
    used = {}
    spans = [(a, a + catalog_sectors), (b, b + catalog_sectors)]
    for index in range(capacity):
        entry=entry_at(blob,index)
        if not entry['flags']&FLAG_USED:continue
        if entry['flags'] not in (FLAG_USED,FLAG_USED|FLAG_DIRECTORY):return False
        name=entry['name']
        if not name or len(name)>MAX_PATH or name in used or any(c in ('','.','..') for c in name.split('/')):return False
        used[name]=entry
        sectors=(entry['size']+SECTOR-1)//SECTOR
        if entry['flags']&FLAG_DIRECTORY:
            if entry['size'] or entry['start']:return False
        elif not sectors:
            if entry['start']:return False
        elif entry['start']<data_start or entry['start']+sectors>sector_count:return False
        if sectors:spans.append((entry['start'],entry['start']+sectors))
        if entry['reserved']:
            if entry['reserved']<data_start or entry['reserved']+METADATA_SECTORS>=sector_count:return False
            spans.append((entry['reserved'],entry['reserved']+METADATA_SECTORS))
    for name in used:
        parts=name.split('/')
        for i in range(1,len(parts)):
            parent=used.get('/'.join(parts[:i]))
            if not parent or not parent['flags']&FLAG_DIRECTORY:return False
    spans.sort()
    if any(spans[i][0]<spans[i-1][1] for i in range(1,len(spans))):return False

    return True


def entry_at(blob, index):
    offset = 24 + index * ENTRY_SIZE
    name, start, size, flags, reserved = struct.unpack_from("<256sQQII", blob, offset)
    text = name.split(b"\0", 1)[0].decode("ascii", "replace")
    return {
        "name": text,
        "start": start,
        "size": size,
        "flags": flags,
        "reserved": reserved,
    }


def write_entry(blob, index, name, start, size, flags, reserved):
    raw = name.encode("ascii")
    if len(raw) > MAX_PATH:
        raise SystemExit("workbench path is too long")
    offset = 24 + index * ENTRY_SIZE
    blob[offset:offset + ENTRY_SIZE] = struct.pack(
        "<256sQQII", raw, start, size, flags, reserved)


def occupied(entries, ignored, candidate, sectors, metadata_lba, catalogs=()):
    end = candidate + sectors
    for start,count in catalogs:
        if candidate<start+count and start<end:return start+count
    for index, entry in enumerate(entries):
        if not entry["flags"] & FLAG_USED:
            continue
        if entry["reserved"] and candidate < entry["reserved"] + METADATA_SECTORS and entry["reserved"] < end:
            return entry["reserved"] + METADATA_SECTORS 
        if index == ignored or entry["size"] == 0:
            continue
        used = (entry["size"] + SECTOR - 1) // SECTOR
        if candidate < entry["start"] + used and entry["start"] < end:
            return entry["start"] + used
    if metadata_lba and candidate < metadata_lba + METADATA_SECTORS and metadata_lba < end:
        return metadata_lba + METADATA_SECTORS
    return 0


def find_sector(entries, sector_count, ignored, metadata_only, catalogs=()):
    candidate = DATA_START
    while candidate + METADATA_SECTORS < sector_count:
        jump = occupied(entries, ignored, candidate, METADATA_SECTORS, 0, catalogs)
        if jump:
            candidate = jump
            continue
        return candidate
    raise SystemExit("SpiceFS image has no free sector for installation")


def find_extent(entries, sector_count, ignored, sectors, metadata_lba, catalogs=()):
    if sectors == 0:
        return 0
    candidate = DATA_START
    while candidate + sectors <= sector_count:
        jump = occupied(entries, ignored, candidate, sectors, metadata_lba, catalogs)
        if jump:
            candidate = jump
            continue
        return candidate
    raise SystemExit("SpiceFS image has no free extent for installation")


def metadata_sector(name, owner=OWNER_ID, group=GROUP_ID,
                    permissions=GROUP_PERMISSIONS, object_id=1):
    blob = bytearray(METADATA_SECTORS * SECTOR)
    blob[0:8] = b"SASMET1\0"
    struct.pack_into("<I", blob, 8, 1)
    meta = bytearray(METADATA_BYTES)
    struct.pack_into("<QQQ", meta, 0, object_id, group, owner)
    raw = name.encode("ascii")
    meta[24:24 + len(raw)] = raw
    # SpiceFSMetadata_t with SPICE_FS_MAX_PATH=255: name occupies 24..280,
    # then four count/reserved bytes, so group_permissions sits at 284.
    meta[284] = permissions
    blob[16:16 + METADATA_BYTES] = meta
    struct.pack_into("<I", blob, 12, checksum(blob, 12))
    return blob


def load_directory(image_path):
    try:
        image = bytearray(open(image_path, "rb").read())
    except FileNotFoundError:
        image = bytearray(16 * 1024 * 1024)
    if len(image) < (DATA_START + 2) * SECTOR:
        raise SystemExit("disk image is too small")
    if len(image) % SECTOR:
        image.extend(b"\0" * (SECTOR - (len(image) % SECTOR)))
    sector_count = len(image) // SECTOR
    superblock = image[0:SECTOR]
    valid_super = (superblock[0:8] == DISK_MAGIC and
                   struct.unpack_from("<IIQ",superblock,8) in ((2,SECTOR,sector_count),(3,SECTOR,sector_count)) and
                   struct.unpack_from("<I", superblock, 56)[0] == checksum(superblock, 56))
    if not valid_super:
        if any(superblock):
            raise SystemExit("sector 0 is neither blank nor a SpiceFS v2/v3 superblock")
        image[0:SECTOR] = pack_superblock(sector_count)
        image[DIRECTORY0 * SECTOR:(DIRECTORY0 * SECTOR) + DIRECTORY_BYTES] = empty_directory(1)
        image[DIRECTORY1 * SECTOR:(DIRECTORY1 * SECTOR) + DIRECTORY_BYTES] = empty_directory(2)
    layout=struct.unpack_from("<QQQQ",image,24)
    legacy=layout==(1,7,6,13) and struct.unpack_from("<I",image,8)[0]==2
    version=struct.unpack_from('<I',image,8)[0]
    a,b,n,data_start=layout
    dynamic=version==3 and n and a>=1 and b>=1 and a+n<=sector_count and b+n<=sector_count and (a+n<=b or b+n<=a) and 13<=data_start<sector_count
    if not dynamic and not legacy and layout!=(DIRECTORY0,DIRECTORY1,DIRECTORY_SECTORS,DATA_START):
        raise SystemExit("unsupported SpiceFS directory layout")
    first_lba,second_lba,sectors,_=layout
    directory_bytes=sectors*SECTOR
    first = bytearray(image[first_lba*SECTOR:first_lba*SECTOR+directory_bytes])
    second = bytearray(image[second_lba*SECTOR:second_lba*SECTOR+directory_bytes])
    first_ok = struct.unpack_from("<I",first,16)[0]==version and directory_valid(first, sector_count, layout)
    second_ok = struct.unpack_from("<I",second,16)[0]==version and directory_valid(second, sector_count, layout)
    if not first_ok and not second_ok:
        raise SystemExit("SpiceFS directories are not valid")
    if second_ok and (not first_ok or struct.unpack_from("<Q", second, 8)[0] >=
                      struct.unpack_from("<Q", first, 8)[0]):
        active = second
        inactive_lba = first_lba
    else:
        active = first
        inactive_lba = second_lba
    if legacy:
        # Repack into a separate in-memory image, retaining every payload and
        # metadata sector. The original file is replaced only after installation.
        old=image
        image=bytearray(len(old))
        image[:SECTOR]=pack_superblock(sector_count)
        upgraded=empty_directory(struct.unpack_from("<Q",active,8)[0]+1)
        cursor=DATA_START
        for index in range((len(active) - 24) // ENTRY_SIZE):
            entry=entry_at(active,index)
            if not entry["flags"]&FLAG_USED:continue
            metadata=entry["reserved"]
            data=entry["start"]
            count=(entry["size"]+SECTOR-1)//SECTOR
            needed=count+(METADATA_SECTORS if metadata else 0)
            if cursor+needed>sector_count:
                raise SystemExit("not enough space to expand SpiceFS directory")
            if metadata:
                image[cursor*SECTOR:(cursor+METADATA_SECTORS)*SECTOR]=old[metadata*SECTOR:(metadata+METADATA_SECTORS)*SECTOR]
                metadata=cursor;cursor+=METADATA_SECTORS
            if count:
                image[cursor*SECTOR:(cursor+count)*SECTOR]=old[data*SECTOR:(data+count)*SECTOR]
                data=cursor;cursor+=count
            write_entry(upgraded,index,entry["name"],data,entry["size"],entry["flags"],metadata)
        struct.pack_into("<I",upgraded,20,checksum(upgraded,20))
        image[DIRECTORY0*SECTOR:DIRECTORY0*SECTOR+DIRECTORY_BYTES]=upgraded
        image[DIRECTORY1*SECTOR:DIRECTORY1*SECTOR+DIRECTORY_BYTES]=upgraded
        active=upgraded;inactive_lba=DIRECTORY1
    capacity=(len(active)-24)//ENTRY_SIZE
    entries = [entry_at(active, index) for index in range(capacity)]
    return image, active, inactive_lba, sector_count, entries


def grow_directory(image,active,entries,sector_count):
    a,b,old_sectors,data_start=struct.unpack_from('<QQQQ',image,24)
    sectors=old_sectors*2
    start=find_extent(entries,sector_count,-1,2*sectors,0,[(a,old_sectors),(b,old_sectors)])
    expanded=bytearray(sectors*SECTOR)
    expanded[:24+len(entries)*ENTRY_SIZE]=active[:24+len(entries)*ENTRY_SIZE]
    struct.pack_into('<QI',expanded,8,struct.unpack_from('<Q',active,8)[0]+1,3)
    struct.pack_into('<I',expanded,20,checksum(expanded,20))
    image[start*SECTOR:(start+sectors)*SECTOR]=expanded
    image[(start+sectors)*SECTOR:(start+2*sectors)*SECTOR]=expanded
    struct.pack_into('<I',image,8,3)
    struct.pack_into('<QQQQ',image,24,start,start+sectors,sectors,data_start)
    struct.pack_into('<I',image,56,checksum(image[:SECTOR],56))
    entries=[entry_at(expanded,i) for i in range((len(expanded)-24)//ENTRY_SIZE)]
    return expanded,start,entries


def parent_name(name):
    if "/" not in name:
        return ""
    return name.rsplit("/", 1)[0]


@contextmanager
def image_lock(image_path):
    # Lock the containing directory so the lock survives image replacement.
    descriptor = os.open(Path(image_path).parent, os.O_RDONLY)
    try:
        fcntl.flock(descriptor, fcntl.LOCK_EX)
        yield
    finally:
        os.close(descriptor)


def install_entries(image_path, items):
    with image_lock(image_path):
        return update_entries(image_path, load_directory(image_path), items)


def update_entries(image_path, state, items, *, remove=(), metadata=None, progress=None):
    image, active, inactive_lba, sector_count, entries = state
    metadata = metadata or {}
    for slot, entry in enumerate(entries):
        if entry["flags"] & FLAG_USED and entry["name"] in remove:
            active[24 + slot * ENTRY_SIZE:24 + (slot + 1) * ENTRY_SIZE] = bytes(ENTRY_SIZE)
            entries[slot] = entry_at(active, slot)
            if progress:
                progress()

    installed = []
    for name, payload in items:
        if not name or len(name.encode("ascii")) > MAX_PATH:
            raise SystemExit(f"path is too long: {name}")
        parent = parent_name(name)
        if parent:
            parent_entry = next((entry for entry in entries
                                 if entry["flags"] & FLAG_USED and
                                 entry["name"] == parent), None)
            if not parent_entry or not parent_entry["flags"] & FLAG_DIRECTORY:
                raise SystemExit(f"parent directory is missing: {parent}")
        slot = next((index for index, entry in enumerate(entries)
                     if entry["flags"] & FLAG_USED and entry["name"] == name), None)
        if slot is None:
            slot = next((index for index, entry in enumerate(entries)
                         if not entry["flags"] & FLAG_USED), None)
        if slot is None:
            slot=len(entries)
            active,inactive_lba,entries=grow_directory(image,active,entries,sector_count)
        a,b,n,_=struct.unpack_from('<QQQQ',image,24)
        catalogs=[(a,n),(b,n)]
        directory = payload is None
        existing_metadata_lba = entries[slot]["reserved"]
        metadata_lba = existing_metadata_lba or find_sector(
            entries, sector_count, slot, True, catalogs)
        entries[slot]["reserved"] = metadata_lba
        if directory:
            start = 0
            size = 0
            flags = FLAG_USED | FLAG_DIRECTORY
        else:
            payload = bytes(payload)
            file_sectors = (len(payload) + SECTOR - 1) // SECTOR
            old_sectors = ((entries[slot]["size"] + SECTOR - 1) // SECTOR
                           if entries[slot]["size"] else 0)
            if (entries[slot]["flags"] & FLAG_USED and
                    not entries[slot]["flags"] & FLAG_DIRECTORY and
                    old_sectors >= file_sectors and entries[slot]["start"]):
                start = entries[slot]["start"]
            else:
                start = find_extent(entries, sector_count, slot, file_sectors,
                                    metadata_lba, catalogs)
            if file_sectors:
                padded = payload + bytes(file_sectors * SECTOR - len(payload))
                image[start * SECTOR:(start + file_sectors) * SECTOR] = padded
            size = len(payload)
            flags = FLAG_USED
        metadata_start = metadata_lba * SECTOR
        metadata_end = metadata_start + METADATA_SECTORS * SECTOR
        stored = image[metadata_start:metadata_end]
        same_object = (
            existing_metadata_lba
            and entries[slot]["flags"] == flags
            and stored[:8] == b"SASMET1\0"
            and struct.unpack_from("<I", stored, 8)[0] == 1
            and struct.unpack_from("<I", stored, 12)[0] == checksum(stored, 12)
            and stored[40:296].split(b"\0", 1)[0] == name.encode("ascii")
        )
        old_id = struct.unpack_from("<Q", stored, 16)[0] if same_object else 0
        if old_id > 1:
            object_id = old_id
        else:
            generation = struct.unpack_from("<Q", active, 8)[0] + 1
            object_id = ((generation & 0xFFFFFFFF) << 32) | metadata_lba
        if same_object and name not in metadata:
            # Refresh the payload while retaining the object's access policy.
            if old_id != object_id:
                struct.pack_into("<Q", stored, 16, object_id)
                struct.pack_into("<I", stored, 12, checksum(stored, 12))
                image[metadata_start:metadata_end] = stored
        else:
            image[metadata_start:metadata_end] = metadata_sector(
                name, object_id=object_id, **metadata.get(name, {})
            )
        entries[slot] = {
            "name": name,
            "start": start,
            "size": size,
            "flags": flags,
            "reserved": metadata_lba,
        }
        write_entry(active, slot, name, start, size, flags, metadata_lba)
        installed.append(name)
        if progress:
            progress()
    generation = struct.unpack_from("<Q", active, 8)[0] + 1
    struct.pack_into("<Q", active, 8, generation)
    struct.pack_into("<I", active, 20, checksum(active, 20))
    image[inactive_lba * SECTOR:(inactive_lba * SECTOR) + len(active)] = active
    layout = struct.unpack_from("<QQQQ", image, 24)
    if not directory_valid(active, sector_count, layout=layout):
        raise SystemExit("updated SpiceFS directory is invalid")
    target=Path(image_path)
    if target.exists():
        original=target.read_bytes()
        if original[:8]==DISK_MAGIC and struct.unpack_from('<I',original,8)[0]==2 and struct.unpack_from('<I',image,8)[0]==3:
            backup=target.with_name(target.name+".before-v3-upgrade")
            if not backup.exists():
                with backup.open("xb") as stream:
                    stream.write(original);stream.flush();os.fsync(stream.fileno())
        if len(original)>=SECTOR and original[:8]==DISK_MAGIC and struct.unpack_from("<Q",original,40)[0]==6:
            backup=target.with_name(target.name+".before-directory-upgrade")
            if not backup.exists():
                with backup.open("xb") as stream:
                    stream.write(original);stream.flush();os.fsync(stream.fileno())
    fd,temporary=tempfile.mkstemp(prefix=target.name+".",dir=target.parent)
    try:
        with os.fdopen(fd,"wb") as stream:
            if target.exists():os.fchmod(stream.fileno(),target.stat().st_mode&0o777)
            stream.write(image);stream.flush();os.fsync(stream.fileno())
        os.replace(temporary,target)
    finally:
        if os.path.exists(temporary):os.unlink(temporary)
    return installed


def install(image_path, program_path, renderer_path=None):
    program = open(program_path, "rb").read()
    if len(program) < 64:
        raise SystemExit("Workbench program is too small")
    entries = [("Workbench", program)]
    if renderer_path:
        font = Path(__file__).resolve().parents[1] / "assets/fonts/DejaVuSans.ttf"
        entries.extend([("System", None), ("System/WebCore", Path(renderer_path).read_bytes()),
                        ("DejaVuSans.ttf", font.read_bytes())])
    install_entries(image_path, entries)
    print(f"installed Workbench ({len(program)} bytes)")


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        raise SystemExit("usage: install_workbench.py <disk-image> <workbench.bin> [webcore.bin]")
    install(*sys.argv[1:])
