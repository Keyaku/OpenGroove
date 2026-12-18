"""net_nat.py: the far ends net_nat.sh needs: a small DHT, and a router's port mapping.

  net_nat.py dht ADDRESS PORT COUNT       COUNT nodes on ADDRESS, ports from PORT: get_peers and announce_peer
                                          (BEP 5, compact IPv4 nodes, BEP 42's "ip"); they share what is announced
  net_nat.py pcp ADDRESS WAN_IF WAN_IP    PCP's MAP (RFC 6887) on ADDRESS:5351, each mapping an nft rule in "nat prerouting"
  net_nat.py upnp ADDRESS WAN_IF WAN_IP   the same as a UPnP Internet Gateway Device: SSDP on ADDRESS:1900, its description and
                                          its WANIPConnection service over HTTP on port 5000
"""
import http.server
import os
import re
import select
import socket
import struct
import subprocess
import sys


def bdec(b, i=0):
    c = b[i:i + 1]
    if c == b'i':
        e = b.index(b'e', i)
        return int(b[i + 1:e]), e + 1
    if c in (b'l', b'd'):
        i += 1
        items = []
        while b[i:i + 1] != b'e':
            v, i = bdec(b, i)
            items.append(v)
        return (items if c == b'l' else dict(zip(items[::2], items[1::2]))), i + 1
    e = b.index(b':', i)
    n = int(b[i:e])
    return b[e + 1:e + 1 + n], e + 1 + n


def benc(v):
    if isinstance(v, int):
        return b'i%de' % v
    if isinstance(v, bytes):
        return b'%d:%s' % (len(v), v)
    if isinstance(v, list):
        return b'l' + b''.join(map(benc, v)) + b'e'
    return b'd' + b''.join(benc(k) + benc(v[k]) for k in sorted(v)) + b'e'


def compact(a):
    return socket.inet_aton(a[0]) + struct.pack('>H', a[1])


def dht(address, port, count):
    nodes = []
    for i in range(count):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind((address, port + i))
        nodes.append((s, os.urandom(20)))
    store = {}
    while True:
        for s in select.select([n[0] for n in nodes], [], [])[0]:
            data, who = s.recvfrom(2048)
            me = next(n[1] for n in nodes if n[0] is s)
            try:
                q = bdec(data)[0]
                a = q[b'a']
                key = a[b'info_hash']
            except (ValueError, KeyError, TypeError):
                continue
            r = {b'id': me}
            if q[b'q'] == b'announce_peer':
                peer = (who[0], who[1] if a.get(b'implied_port') else a[b'port'])
                store.setdefault(key, set()).add(peer)
                print('announced', key.hex()[:8], peer, flush=True)
            else:
                r[b'nodes'] = b''.join(n[1] + compact(n[0].getsockname()) for n in nodes if n[0] is not s)
                r[b'token'] = b'tk'
                if key in store:
                    r[b'values'] = [compact(p) for p in sorted(store[key])]
            s.sendto(benc({b't': q[b't'], b'y': b'r', b'r': r, b'ip': compact(who)}), who)


def forward(wan_if, outside, host, inside):
    """The mapping as a router makes it: in by the port, and what the device sends from its port out by the same one."""
    subprocess.run(['nft', 'add', 'rule', 'ip', 'nat', 'prerouting', 'iifname', wan_if, 'udp', 'dport', str(outside), 'dnat', 'to',
                    '%s:%d' % (host, inside)], check=True)
    subprocess.run(['nft', 'insert', 'rule', 'ip', 'nat', 'postrouting', 'oifname', wan_if, 'ip', 'saddr', host, 'udp', 'sport',
                    str(inside), 'masquerade', 'to', ':%d' % outside], check=True)


def upnp(address, wan_if, wan_ip):
    service = 'urn:schemas-upnp-org:service:WANIPConnection:1'
    device = 'urn:schemas-upnp-org:device:%s:1'
    description = ('<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><device><deviceType>' + device % 'InternetGatewayDevice'
                   + '</deviceType><deviceList><device><deviceType>' + device % 'WANDevice' + '</deviceType><deviceList><device><deviceType>'
                   + device % 'WANConnectionDevice' + '</deviceType><serviceList><service><serviceType>' + service
                   + '</serviceType><controlURL>/ctl</controlURL><eventSubURL>/evt</eventSubURL><SCPDURL>/scpd.xml</SCPDURL></service>'
                   '</serviceList></device></deviceList></device></deviceList></device></root>').encode()

    class Handler(http.server.BaseHTTPRequestHandler):
        def answer(self, body):
            self.send_response(200)
            self.send_header('Content-Type', 'text/xml')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            self.answer(description)

        def do_POST(self):
            body = self.rfile.read(int(self.headers['Content-Length'])).decode()
            action = self.headers['SOAPAction'].strip('"').split('#')[1]
            field = dict(re.findall(r'<(New\w+)>([^<]*)</', body))
            out = ''
            if action == 'AddPortMapping':
                forward(wan_if, int(field['NewExternalPort']), field['NewInternalClient'], int(field['NewInternalPort']))
                print('mapped', field['NewExternalPort'], 'to', field['NewInternalClient'], field['NewInternalPort'], flush=True)
            elif action == 'DeletePortMapping':
                print('unmapped', field['NewExternalPort'], flush=True)
            elif action == 'GetExternalIPAddress':
                out = '<NewExternalIPAddress>%s</NewExternalIPAddress>' % wan_ip
            self.answer(('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:%sResponse xmlns:u="%s">'
                         '%s</u:%sResponse></s:Body></s:Envelope>' % (action, service, out, action)).encode())

        def log_message(self, *args):
            pass

    if os.fork() == 0:
        http.server.HTTPServer((address, 5000), Handler).serve_forever()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((address, 1900))
    while True:
        q, who = s.recvfrom(1500)
        if q.startswith(b'M-SEARCH') and b'InternetGatewayDevice' in q:
            s.sendto(('HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: %s\r\nUSN: uuid:0\r\nEXT:\r\nLocation: http://%s:5000/desc.xml\r\n\r\n'
                      % (device % 'InternetGatewayDevice', address)).encode(), who)


def pcp(address, wan_if, wan_ip):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((address, 5351))
    while True:
        q, who = s.recvfrom(1100)
        if len(q) < 60 or q[0] != 2 or q[1] != 1:
            continue
        lease, inside, outside = struct.unpack('>I', q[4:8])[0], *struct.unpack('>HH', q[40:44])
        if lease:
            forward(wan_if, outside, who[0], inside)
        print('mapped' if lease else 'unmapped', outside, 'to', who[0], inside, flush=True)
        s.sendto(bytes([2, 0x81, 0, 0]) + struct.pack('>II', lease, 1) + bytes(12) + q[24:42] + struct.pack('>H', outside)
                 + bytes(10) + b'\xff\xff' + socket.inet_aton(wan_ip), who)


if __name__ == '__main__':
    if sys.argv[1] == 'dht':
        dht(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]))
    else:
        {'pcp': pcp, 'upnp': upnp}[sys.argv[1]](*sys.argv[2:5])
