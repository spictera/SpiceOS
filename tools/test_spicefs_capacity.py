#!/usr/bin/env python3
"""Check lossless, atomic expansion of a full legacy SpiceFS v2 directory."""
from pathlib import Path
import struct,tempfile
import install_workbench as fs

def legacy_image():
    image=bytearray(2*1024*1024)
    image[:512]=fs.pack_superblock(len(image)//512)
    struct.pack_into('<I',image,8,2)
    struct.pack_into('<QQQQ',image,24,1,7,6,13)
    struct.pack_into('<I',image,56,fs.checksum(image[:512],56))
    # Build the short v2 catalog with the current 280-byte entry layout.
    directory=bytearray(3072)
    directory[0:8]=b"SASDIR1\0"
    struct.pack_into('<QII',directory,8,41,2,0)
    expected={}
    cursor=13
    for index in range((len(directory)-24)//fs.ENTRY_SIZE):
        name=f'file{index}'
        data=(f'original content {index} '.encode())*(index+1)
        metadata=fs.metadata_sector(name)
        # Distinct owner IDs test that metadata is preserved, not regenerated.
        struct.pack_into('<Q',metadata,32,9000+index)
        struct.pack_into('<I',metadata,12,fs.checksum(metadata,12))
        reserved=cursor;image[cursor*512:(cursor+fs.METADATA_SECTORS)*512]=metadata;cursor+=fs.METADATA_SECTORS
        start=cursor;count=(len(data)+511)//512
        image[cursor*512:cursor*512+len(data)]=data;cursor+=count
        fs.write_entry(directory,index,name,start,len(data),fs.FLAG_USED,reserved)
        expected[name]=(data,metadata)
    struct.pack_into('<I',directory,20,fs.checksum(directory,20))
    image[512:7*512]=directory;image[7*512:13*512]=directory
    return image,expected

with tempfile.TemporaryDirectory(prefix='spiceos-capacity-') as tmp:
    target=Path(tmp)/'disk.img';original,expected=legacy_image();target.write_bytes(original)
    fs.install_entries(target,[('new-file',b'new contents')])
    assert target.with_name('disk.img.before-directory-upgrade').read_bytes()==original
    image,active,_,_,entries=fs.load_directory(target)
    assert len(entries)==21 and fs.directory_valid(active,len(image)//512)
    for entry in entries:
        if entry['name'] in expected:
            data,metadata=expected.pop(entry['name'])
            assert image[entry['start']*512:entry['start']*512+entry['size']]==data
            assert image[entry['reserved']*512:(entry['reserved']+fs.METADATA_SECTORS)*512]==metadata
    assert not expected
    fs.install_entries(target,[(f'extra{n}',b'x') for n in range(10)])
    assert sum(bool(e['flags']&1) for e in fs.load_directory(target)[-1])==21
    fs.install_entries(target,[(f'grown{n}',b'payload') for n in range(300)])
    image,active,_,_,entries=fs.load_directory(target)
    assert len(entries)>321 and sum(bool(e['flags']&1) for e in entries)==321
    assert struct.unpack_from('<I',image,8)[0]==3
    assert fs.directory_valid(active,len(image)//512,layout=struct.unpack_from('<QQQQ',image,24))
    for n in range(300):
        entry=next(e for e in entries if e['name']==f'grown{n}')
        assert image[entry['start']*512:entry['start']*512+entry['size']]==b'payload'
    # Failed migrations must not replace the old disk or create a backup.
    broken=Path(tmp)/'broken.img';bad=bytearray(original)
    bad[512]^=255;bad[7*512]^=255;broken.write_bytes(bad)
    try:fs.install_entries(broken,[('new',b'x')])
    except SystemExit:pass
    else:raise AssertionError('Accepted corrupt directory copies')
    assert broken.read_bytes()==bad
    assert not broken.with_name('broken.img.before-directory-upgrade').exists()
print('PASS: full 10-to-21 directory migration, payloads, metadata, backup, repeated dynamic growth and failed-install atomicity')
