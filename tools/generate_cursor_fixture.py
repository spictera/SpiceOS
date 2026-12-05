"""Create a large empty-file directory in one catalog commit for cursor tests."""
import struct
from install_workbench import install_entries,load_directory,grow_directory,find_extent,metadata_sector,checksum,SECTOR,ENTRY_SIZE

def populate(disk,count=384):
    install_entries(disk,[("Busy",None)])
    image,active,_,sectors,entries=load_directory(disk)
    while sum(not (e['flags']&1) for e in entries)<count:
        active,_,entries=grow_directory(image,active,entries,sectors)
    a,b,n,_=struct.unpack_from('<QQQQ',image,24)
    metadata=find_extent(entries,sectors,-1,count,0,[(a,n),(b,n)])
    slots=[i for i,e in enumerate(entries) if not e['flags']&1]
    for index,slot in enumerate(slots[:count]):
        name=f'Busy/document-{index:03}.txt';lba=metadata+index
        image[lba*SECTOR:(lba+1)*SECTOR]=metadata_sector(name)
        struct.pack_into('<64sQQII',active,24+slot*ENTRY_SIZE,name.encode(),0,0,1,lba)
    struct.pack_into('<Q',active,8,struct.unpack_from('<Q',active,8)[0]+1)
    struct.pack_into('<I',active,20,checksum(active,20))
    image[a*SECTOR:a*SECTOR+len(active)]=active;image[b*SECTOR:b*SECTOR+len(active)]=active
    disk.write_bytes(image)
    # Validate the fixture through the normal host reader before booting it.
    _,_,_,_,loaded=load_directory(disk)
    assert sum(e['name'].startswith('Busy/document-') for e in loaded)==count
