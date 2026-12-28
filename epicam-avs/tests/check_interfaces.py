# SPDX-License-Identifier: MIT
"""Static consistency checks across WDK descriptors and the signed INF input."""
from pathlib import Path
import re
import uuid

src = Path(__file__).resolve().parents[1] / "src"
device = (src / "device.hxx").read_text()
inf = (src / "EpiCamAvs.inf").read_text()
formats = (src / "formats.hxx").read_text()
refs = re.findall(r'(?m)^Ref(\d)="\{([^}]+)\}"', inf)
assert len(refs) == len(set(g for _, g in refs)) == 3
for i, title in enumerate(("Front", "Rear Wide", "Rear Ultrawide")):
    guid = uuid.UUID(dict(refs)[str(i)])
    words = (guid.time_low, guid.time_mid, guid.time_hi_version, *guid.bytes[8:])
    assert "".join(f"{n:x}" for n in words) in device.lower().replace("0x","").replace(",","").replace("{","")
    assert f'Name{i}="Nothing Phone (1) {title}"' in inf
    for category in ("Camera","Video","Capture"):
        assert f"AddInterface=%{category}%,%Ref{i}%,Interface{i}" in inf
    assert f"[Interface{i}]\nAddReg=Reg{i}\n[Reg{i}]\nHKR,,CLSID,,%Proxy%\nHKR,,FriendlyName,,%Name{i}%" in inf
for guid in ("E5323777-F976-4F5B-9B55-B94699C46E44","6994AD05-93EF-11D0-A3CC-00A0C9223196",
             "65E8773D-8F56-11D0-A3B9-00A0C9223196","17CCA71B-ECD7-11D0-B908-00A0C9223196"):
    assert guid in inf
assert inf.count("AddInterface=") == 9
assert device.index("KsCreateFilterFactory(") < device.index("IoSetDeviceInterfacePropertyData(") < device.index("KsFilterFactorySetDeviceClassesState(factory,TRUE)")
assert "DEVPROP_TYPE_BINARY" in device and "0x540B947E" in device
policy = (src / "policy.hxx").read_text()
pipeline = (src / "pipeline.hxx").read_text()
assert "for (unsigned i=0;i<kFormats;++i) InitRange(ranges[i],formats[i]);" in device
assert "if (Offer(camera,id)>>i&1) rangesOf[camera][id][d.DataRangesCount++]=&ranges[i].DataRange;" in formats
assert "job.Raw,job.Room,&job.Wb,0,f.W,f.H," in pipeline         # never rotated
assert "EPC_SLOT_SIZE" not in pipeline and "EPC_ROOM_SIZE" not in pipeline and "EPC_RING_SIZE" not in pipeline
# Threads are joined from other processes; memory that the camera may still reach is never used again
assert pipeline.count("PsCreateSystemThread(") == 1 and "OBJ_KERNEL_HANDLE" in pipeline
assert pipeline.count("poisoned=true") == 1 and "if (Unsafe(r.Quiet!=0,h.Stuck,r.Mapping.Unwind.Status)) poisoned=true;" in pipeline
assert "KSPIN_FLAG_INITIATE_PROCESSING_ON_EVERY_ARRIVAL" in formats
assert "1.0.0.7" in inf and "FILEVERSION 1,0,0,7" in (src / "version.rc").read_text()
assert "d.DataRanges=rangesOf[camera][id];" in formats and "p.InstancesPossible=1" in formats
assert not re.search(r"[0-9A-Fa-f]{40}", (src / "build_epicam_avs.cmd").read_text())
print("PASS: three reference GUIDs, nine INF registrations, names, categories, PLD order, pin formats")

# V2 pin IDs are ordinal strings. The KS descriptor carries the actual GUID.
names = ["VIDEO_PREVIEW", "VIDEO_CAPTURE", "IMAGE"]
for pin, name in enumerate(names):
    assert f'PINNAME_{name}="Pin{pin}"' in inf and f'InitPin(i,{pin},PINNAME_{name});' in device
formats_list = [tuple(map(int, row)) for row in re.findall(r'\{(\d+),(\d+),k(\d+)\}', policy.split('constexpr unsigned kFormats')[0])]
for fps, interval in [(30,333333),(60,166667),(120,83333)]:
    assert f'k{fps}={interval}' in policy
assert 'pin==2 ? photo[camera] : video[camera]' in policy
def offered(c, pin):
    mask = re.search(('photo' if pin == 2 else 'video')+r'\[\]=\{([^}]+)\}',policy)[1]
    bits = int(mask.split(',')[c],0)
    assert bits >> len(formats_list) == 0
    return {f for i,f in enumerate(formats_list) if bits >> i & 1}

count = 0
for c in range(3):
    reg = inf.split(f'[Reg{c}]\n')[1].split('\n[')[0]
    assert reg.count('HKR,,"OEMCameraProfileVersion",0x00010001,2') == 1
    groups = {}
    for line in reg.splitlines():
        if 'Profiles' not in line: continue
        m = re.fullmatch(r'HKR,"Profiles\\KSCAMERAPROFILE_(\w+,\d+)","MTF(\d+)",0,"%PINNAME_(\w+)%:(\(!\)|\(\(RES==(\d+),(\d+);FRT==(\d+),1;SUT==NV12\)\))"', line)
        assert m,line
        key, index, name, value, w,h,fps = m.groups()
        pin = names.index(name)
        items = groups.setdefault(key,[])
        assert len(items)==int(index),line
        mode = None if value=='(!)' else tuple(map(int,(w,h,fps)))
        assert mode is None or mode in offered(c,pin),line
        items.append((pin,mode))
        count += 1
    rates = [[],[120,60],[60]][c]
    assert set(groups)=={'Legacy,0','BalancedVideoAndPhoto,0','HighQualityPhoto,0'} | {f'HighFrameRate,{i}' for i in range(len(rates))}
    for key,items in groups.items():
        expected = set()
        for pin in range(3):
            modes = offered(c,pin)
            if key.startswith('HighFrameRate'):
                modes = {m for m in modes if m[2]==rates[int(key[-1])]}
            elif key.startswith('HighQualityPhoto'):
                modes = {m for m in modes if (pin==0 and m[0]<=1920 and m[2]==30) or (pin==2 and (not c or m[0]>=3840))}
            else:
                modes = {m for m in modes if (c==1 or m[2]<=60) and (key.startswith('Legacy') or m[0]<8000)}
            expected.update((pin,m) for m in modes or {None})
        assert set(items)==expected and len(items)==len(expected),(c,key)
assert count==inf.count('Profiles\\')
print(f'PASS: all {count} MTF entries, 12 profiles, exact pin IDs and formats')
