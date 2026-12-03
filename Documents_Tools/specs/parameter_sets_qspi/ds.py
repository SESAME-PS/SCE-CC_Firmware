import socket, struct, math
s=socket.create_connection(('10.1.22.208',2009),3)
def tx(t,a,v,f=False):
    raw = struct.unpack('<I',struct.pack('<f',v))[0] if f else v
    s.sendall(struct.pack('<HHI',t,a,raw)); st,ad,val=struct.unpack('<hHI',s.recv(8))
    return st,ad,(round(struct.unpack('<f',struct.pack('<I',val))[0],4) if f else val)
for name,args in [('control',(5,0,0)),('W par17=9',(4,17,9)),('R par17',(3,17,0)),('W par12=nan',(4,12,math.nan,True)),
                  ('R par12',(3,12,0,True)),('W reg79=inf',(2,79,math.inf,True)),('R reg79',(1,79,0,True)),
                  ('W reg79=6.0',(2,79,6.0,True)),('W reg31 RO',(2,31,0))]:
    print(f'{name:12s}', tx(*args))
