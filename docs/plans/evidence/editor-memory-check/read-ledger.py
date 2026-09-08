import ctypes, struct, json, re, datetime, sys
from pathlib import Path
root=Path(__file__).parent
snapshot=sys.argv[1]
s=(root/snapshot).read_text()
m=re.search(r'^([0-9A-F]+) bytes .* at ([0-9A-F]+) by BackTrace1507CCB7',s,re.M)
assert m, 'Expected matching-PDB ledger allocation not found in this process snapshot'
size=int(m[1],16);base=int(m[2],16)
k=ctypes.WinDLL('kernel32',use_last_error=True)
k.OpenProcess.argtypes=[ctypes.c_ulong,ctypes.c_int,ctypes.c_ulong];k.OpenProcess.restype=ctypes.c_void_p
k.ReadProcessMemory.argtypes=[ctypes.c_void_p,ctypes.c_void_p,ctypes.c_void_p,ctypes.c_size_t,ctypes.POINTER(ctypes.c_size_t)]
k.CloseHandle.argtypes=[ctypes.c_void_p]
h=k.OpenProcess(0x410,False,30528);assert h
buf=ctypes.create_string_buffer(size);n=ctypes.c_size_t()
try:assert k.ReadProcessMemory(h,base,buf,size,ctypes.byref(n))
finally:k.CloseHandle(h)
b=buf.raw;records=[]
for i in range((size-64)//104):
 off=64+i*104;idx,gen=struct.unpack_from('<II',b,off);state=b[off+72]
 if idx!=i or state not in [0,1,2]:break
 domain,progress,submitted=struct.unpack_from('<QQQ',b,off+80)
 records.append({'index':idx,'generation':gen,'state':state,'progress':progress,'submitted':submitted})
assert len(records)>1000
retiring=[x for x in records if x['state']==2]
out={'utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'pid':30528,'snapshot':snapshot,'source':'ReadProcessMemory read-only; offsets validated by matching-PDB CDB dt/sizeof for this binary only','record_size':104,'array_offset_from_heap_allocation':64,'consecutive_valid_records':len(records),'allocation_bytes':size,'states':{str(st):sum(x['state']==st for x in records) for st in [0,1,2]},'state_names':{'0':'Free','1':'Live','2':'Retiring'},'first_retiring':retiring[:3],'last_retiring':retiring[-3:]}
(root/(Path(snapshot).stem+'-records.json')).write_text(json.dumps(out,indent=2));print(json.dumps(out))
