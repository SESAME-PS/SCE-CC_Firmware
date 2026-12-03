import socket, sys
s=socket.create_connection(('10.1.22.208',2008),3); s.settimeout(0.4)
def rd():
    out=b''
    try:
        while True:
            d=s.recv(4096)
            if not d: break
            out+=d
    except socket.timeout: pass
    return out.decode(errors='replace').replace('\r','').strip()
rd()
for c in sys.argv[1:]:
    s.sendall((c+'\r\n').encode()); print(f'{c:22s} -> {rd()}')
