"""Write files to the microSD through the game chooser's USB connection."""
import argparse
import hashlib
from pathlib import Path
import time
from gamepad_link import serial_port

class Client:
    def __init__(self,port):
        self.port=serial_port();self.port.dtr=False;self.port.rts=False;self.port.port=port;self.port.open()
        import termios
        attrs=termios.tcgetattr(self.port.fileno());attrs[2]&=~termios.HUPCL;termios.tcsetattr(self.port.fileno(),termios.TCSANOW,attrs)
        self.port.timeout=0.2
        self.send('PING');self.response('PONG',10)
    def close(self):self.port.close()
    def send(self,line):self.port.write((line+'\n').encode());self.port.flush()
    def response(self,prefix,timeout):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            line=self.port.readline().decode('ascii','replace').strip()
            if not line.startswith('FILE '):continue
            value=line[5:]
            if value.startswith('ERROR'):raise RuntimeError(value)
            if value==prefix or value.startswith(prefix+' '):return value
        raise TimeoutError(prefix)
    def put(self,source,name):
        size=source.stat().st_size;digest=hashlib.sha256(source.read_bytes()).hexdigest()
        self.send(f'BEGIN {name.encode().hex()} {size} {digest}');self.response('READY',10)
        offset=0;lastPrint=0
        with source.open('rb') as f:
            while block:=f.read(1024):
                command=f'DATA {offset} {block.hex()}';offset+=len(block)
                for attempt in range(3):
                    self.send(command)
                    try:self.response(f'ACK {offset}',3);break
                    except TimeoutError:
                        if attempt==2:raise
                if time.monotonic()-lastPrint>=1:
                    print(f'{name}: {offset}/{size} bytes',flush=True);lastPrint=time.monotonic()
        print(f'{name}: verifying SHA-256 on card...',flush=True)
        self.send('END');reply=self.response('DONE',180)
        _,actualSize,actualHash=reply.split()
        if int(actualSize)!=size or actualHash!=digest:raise RuntimeError('Verification mismatch')
        print(f'{name}: verified {size} bytes, SHA-256 {digest}',flush=True)
    def list(self):
        self.send('LIST')
        while True:
            value=self.response_any(10)
            if value=='OK list':return
            if value.startswith('ITEM '):
                _,size,name=value.split();print(size,bytes.fromhex(name).decode())
    def response_any(self,timeout):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            line=self.port.readline().decode('ascii','replace').strip()
            if line.startswith('FILE ERROR'):raise RuntimeError(line)
            if line.startswith('FILE '):return line[5:]
        raise TimeoutError('reply')

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--port',required=True)
    sub=p.add_subparsers(dest='command',required=True);sub.add_parser('list');h=sub.add_parser('hash');h.add_argument('name')
    put=sub.add_parser('put');put.add_argument('file',type=Path);put.add_argument('--name')
    args=p.parse_args();client=Client(args.port)
    try:
        if args.command=='list':client.list()
        elif args.command=='hash':
            client.send('HASH '+args.name.encode().hex());print(client.response('SHA',180))
        else:client.put(args.file,args.name or args.file.name)
    finally:client.close()
if __name__=='__main__':main()
