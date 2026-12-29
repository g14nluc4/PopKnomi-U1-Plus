#!/usr/bin/env python3
"""Offline preflight only. Never connects to or writes a device."""
import argparse, hashlib, struct, zlib
from pathlib import Path
EXPECTED=[('nvs',1,2,0x9000,0x5000,0),('otadata',1,0,0xe000,0x2000,0),('app0',0,0x10,0x10000,0x480000,0),('app1',0,0x11,0x490000,0x480000,0),('spiffs',1,0x82,0x910000,0x6e0000,0),('coredump',1,3,0xff0000,0x10000,0)]

def check(ok,msg):
    if not ok: raise ValueError(msg)

def ota_entry(seq,state):
    raw=struct.pack('<I',seq)
    return raw+b'\xff'*20+struct.pack('<II',state,zlib.crc32(raw,0xffffffff))

def inspect_stock(b):
    check(len(b)==0x1000000,'Expected complete 16 MiB flash dump.')
    check(b[0x1000]==0xe9 and b[0x10000]==0xe9,'Expected readable ESP32 bootloader/app0.')
    tab=b[0x8000:0x9000]; entries=[]
    for i in range(0,0x1000,32):
        magic,typ,sub,off,size,label,flags=struct.unpack_from('<HBBII16sI',tab,i)
        if magic!=0x50aa: break
        entries.append((label.split(b'\0')[0].decode('ascii'),typ,sub,off,size,flags))
    check(entries==EXPECTED,'Stock partition table differs. STOP; do not flash.')
    check(tab[i:i+16]==b'\xeb\xeb'+b'\xff'*14 and tab[i+16:i+32]==hashlib.md5(tab[:i]).digest(),'Partition MD5 missing or invalid.')
    # ESP-IDF app descriptor is at the start of the first segment (0x20).
    app=b[0x10000:0x490000]
    check(struct.unpack_from('<I',app,0x20)[0]==0xabcd5432,'App descriptor not found.')
    version=app[0x30:0x50].split(b'\0')[0]
    project=app[0x50:0x70].split(b'\0')[0]
    check(project==b'pop_knomi' and version==b'V1.0.5-31-g367d9d5','Stock software is not the verified PopKnomi version. STOP.')
    check(b[0x490000:0x910000]==b'\xff'*0x480000,'Stock app1 is not blank. STOP to avoid losing another image.')
    ota=b[0xe000:0x10000]
    check(ota[:32]==ota_entry(1,2) and ota[32:]==b'\xff'*(0x2000-32),'Expected stock app0 selection (seq=1, VALID) and empty second sector. STOP.')
    return ota

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup',type=Path);parser.add_argument('second_backup',type=Path)
    parser.add_argument('--out',type=Path,default=Path('local_private'))
    a=parser.parse_args()
    try:
        b=a.backup.read_bytes(); second=a.second_backup.read_bytes()
        check(b==second,'Two full readbacks differ. STOP.')
        ota=inspect_stock(b)
        a.out.mkdir(exist_ok=True,parents=True)
        files={'Original_OTA.bin':ota,'Original_Partitions.bin':b[0x8000:0x9000],
               'Boot_App1_NEW.bin':ota_entry(2,0)+b'\xff'*(4096-32)}
        check(not any((a.out/n).exists() for n in files),'Destination already has files. Use a fresh private directory.')
        for n,data in files.items(): (a.out/n).write_bytes(data)
        print('Backup SHA256:',hashlib.sha256(b).hexdigest());print('Offline preflight passed. Nothing was flashed.')
        print('Keep local_private and both flash dumps private. Verify eFuses and hardware independently before flashing.')
    except (OSError,ValueError,UnicodeError,struct.error) as exc:
        parser.exit(1,f'STOP: {exc}\n')
if __name__=='__main__':main()
