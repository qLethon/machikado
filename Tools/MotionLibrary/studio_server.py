"""Select whole gameplay records from the exact banks used for preview."""
import argparse
from io import BytesIO
from zipfile import ZipFile, ZIP_DEFLATED
import functools
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import socket
from pathlib import Path
import struct
from tempfile import NamedTemporaryFile
import threading
from urllib.request import urlopen
import webbrowser

from choices import CHOICES, DEFAULT_CHOICE, RIGS

ROOT=Path(__file__).resolve().parent

class StudioServer(ThreadingHTTPServer):
    allow_reuse_address=False
    def server_bind(self):
        # Windows otherwise permits two HTTP servers to accept on the same port.
        if hasattr(socket,"SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET,socket.SO_EXCLUSIVEADDRUSE,1)
        super().server_bind()

class Bank:
    def __init__(self,path):
        self.data=memoryview(path.read_bytes())
        d=self.data
        assert bytes(d[:4])==b"MWM1"
        bones,count=struct.unpack_from("<BH",d,4)
        pos=7
        for _ in range(bones):pos+=1+d[pos]
        self.bones=bytes(d[7:pos])
        self.n=bones
        self.records={}
        for _ in range(count):
            start=pos
            key=bytes(d[pos+1:pos+1+d[pos]]).decode("ascii")
            pos+=1+d[pos]
            _,_,channels=struct.unpack_from("<HBH",d,pos)
            pos+=5
            for _ in range(channels):
                bone,kind,frames=struct.unpack_from("<BBH",d,pos)
                if bone>=bones:raise ValueError(key)
                pos+=4+4*(4,3,1)[kind]*frames
            self.records[key]=d[start:pos]
        assert pos==len(d) and len(self.records)==count
    def header(self,count):
        return b"MWM1"+struct.pack("<BH",self.n,count)+self.bones

@functools.lru_cache(maxsize=8)
def bank(rig,v):
    return Bank(ROOT/"Banks"/(rig+"-"+v+".bin"))

def encoded(obj):
    return json.dumps(obj,ensure_ascii=False,separators=(",",":")).encode()

def save_atomic(path,data):
    with NamedTemporaryFile(dir=path.parent,delete=False,suffix=".tmp") as f:
        temp=Path(f.name)
        try:f.write(data);f.flush();os.fsync(f.fileno())
        except BaseException:
            f.close();temp.unlink(missing_ok=True);raise
    try:os.replace(temp,path)
    finally:temp.unlink(missing_ok=True)

def selections(file):
    if not file.exists():return {}
    with file.open("rb") as f:
        magic,size=struct.unpack("<4sI",f.read(8))
        if magic not in (b"MWS1",b"MWS2") or size>200000:raise ValueError("Invalid selections")
        return json.loads(f.read(size))

def store(file,rig,picks):
    if not picks:
        file.unlink(missing_ok=True)
        return
    records=[]
    base=bank(rig,DEFAULT_CHOICE)
    for key,v in sorted(picks.items()):
        variant=bank(rig,v)
        if base.bones!=variant.bones:raise ValueError("Skeleton mismatch")
        records.append(variant.records[key])
    meta=encoded(picks)
    save_atomic(file,b"MWS2"+struct.pack("<I",len(meta))+meta+base.header(len(records))+b"".join(records))

def export_banks(picks):
    """Package the chosen records as complete game banks for a distributable build."""
    result=BytesIO()
    with ZipFile(result,"w",ZIP_DEFLATED,compresslevel=3) as archive:
        for rig in RIGS:
            default=bank(rig,DEFAULT_CHOICE)
            records=[]
            for key,record in default.records.items():
                v=picks[rig].get(key)
                records.append(bank(rig,v).records[key] if v else record)
            path="Content/District/FPS/motion-"+rig.lower()+".bin"
            archive.writestr(path,default.header(len(records))+b"".join(records))
        archive.writestr("selection.json",encoded(picks))
    return result.getvalue()

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--state",type=Path,default=Path(os.environ["LOCALAPPDATA"])/"Mapwar/MotionStudio")
    p.add_argument("--port",type=int,default=56555)
    p.add_argument("--no-browser",action="store_true")
    args=p.parse_args()
    args.state.mkdir(exist_ok=True,parents=True)
    mutex=threading.Lock()
    raw_catalog=(ROOT/"catalog.json").read_bytes()
    catalog=json.loads(raw_catalog)
    revision=hashlib.sha256(raw_catalog)
    revision.update(str(args.state.resolve()).encode())
    for path in sorted((ROOT/"Banks").glob("*.bin")):
        stat=path.stat()
        revision.update(f"{path.name}:{stat.st_size}:{stat.st_mtime_ns}".encode())
    version=revision.hexdigest()
    keys={c["id"] for c in catalog}
    def file(r):return args.state/(r.lower()+".mws")
    armed={c["id"] for c in catalog if c.get("weapon")}
    class Handler(BaseHTTPRequestHandler):
        def log_message(self,*args):pass
        def reply(self,data,kind="application/json",status=200,download=False):
            self.send_response(status)
            self.send_header("Content-Type",kind)
            self.send_header("Content-Length",str(len(data)))
            self.send_header("X-Content-Type-Options","nosniff")
            self.send_header("Cache-Control","no-store")
            if download:self.send_header("Content-Disposition",'attachment; filename="Mapwar-Selected-Motions.zip"')
            self.end_headers()
            try:self.wfile.write(data)
            except (ConnectionError,BrokenPipeError):pass
        def local(self):
            return self.headers.get("Host")=="127.0.0.1:"+str(self.server.server_port)
        def do_GET(self):
            if not self.local():return self.reply(b"{}",status=403)
            path=self.path.split("?")[0].strip("/")
            route=path.split("/")
            try:
                if path=="api/info":return self.reply(encoded({"id":"mapwar-game-motion-studio","defaultChoice":DEFAULT_CHOICE,"revision":version}))
                if path=="api/export":
                    with mutex:result={r:selections(file(r)) for r in RIGS}
                    return self.reply(export_banks(result),"application/zip",download=True)
                if path=="api/picks":
                    with mutex:result={r:selections(file(r)) for r in RIGS}
                    return self.reply(encoded(result))
                if len(route)==4 and route[0]=="clip" and route[1] in RIGS and route[2] in CHOICES and route[3] in keys:
                    b=bank(route[1],route[2])
                    return self.reply(b.header(1)+bytes(b.records[route[3]]),"application/octet-stream")
                static={"":("index.html","text/html; charset=utf-8"),"style.css":("style.css","text/css"),"player.js":("player.js","text/javascript"),"catalog.json":("catalog.json","application/json")}
                static.update({"rig/"+r:("Rigs/"+r+".glb","model/gltf-binary") for r in RIGS})
                if path in static:
                    f,t=static[path];return self.reply((ROOT/f).read_bytes(),t)
                return self.reply(b"{}",status=404)
            except (KeyError,ValueError,OSError):return self.reply(b'{"error":"data unavailable"}',status=500)
        def do_POST(self):
            if not self.local() or self.headers.get("Origin")!="http://"+self.headers.get("Host","") or self.headers.get("X-Motion-Studio")!="choose":return self.reply(b"{}",status=403)
            if self.path!="/api/choose":return self.reply(b"{}",status=404)
            try:
                n=int(self.headers["Content-Length"])
                if not 0<n<=4096:raise ValueError()
                req=json.loads(self.rfile.read(n))
                r,v,clips=req["rig"],req["choice"],req["clips"]
                if r not in RIGS or (v is not None and v not in CHOICES) or not isinstance(clips,list) or not 1<=len(clips)<=5 or any(k not in keys for k in clips):raise ValueError()
            except (KeyError,ValueError,TypeError):return self.reply(b"{}",status=400)
            try:
                with mutex:
                    picks=selections(file(r))
                    for k in clips:
                        if v is None or v==DEFAULT_CHOICE:picks.pop(k,None)
                        else:picks[k]=v
                    store(file(r),r,picks)
                self.reply(encoded(picks))
            except (OSError,ValueError,KeyError):self.reply(b'{"error":"save failed"}',status=500)
    port=args.port
    while True:
        try:
            http=StudioServer(("127.0.0.1",port),Handler)
            break
        except OSError:
            address=f"http://127.0.0.1:{port}"
            with urlopen(address+"/api/info",timeout=3) as response:info=json.load(response)
            if info.get("id")!="mapwar-game-motion-studio":raise
            if info.get("revision")==version:
                if not args.no_browser:webbrowser.open(address)
                return
            # Leave an earlier audition open while serving the installed banks.
            if port==65535:raise
            port+=1
    # Store choices against the currently installed bank so earlier selections
    # retain their variant when joints or recorded curves change.
    for rig in RIGS:
        saved=file(rig)
        if not saved.is_file():continue
        try:
            picks=selections(saved)
            if not isinstance(picks,dict) or any(k not in keys or v not in CHOICES for k,v in picks.items()):
                raise ValueError("Unknown motion selection")
        except (ValueError,TypeError,struct.error) as exc:
            print(f"Could not load {saved}: {exc}",flush=True)
            continue
        with saved.open("rb") as current:legacy=current.read(4)==b"MWS1"
        if legacy:
            picks={key:("Kimodo"+v[-1] if key in armed else v) for key,v in picks.items()}
        store(saved,rig,{k:v for k,v in picks.items() if v!=DEFAULT_CHOICE})
    if not args.no_browser:webbrowser.open("http://127.0.0.1:"+str(http.server_port))
    http.serve_forever()

if __name__=="__main__":main()
