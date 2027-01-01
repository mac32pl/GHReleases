#!/usr/bin/env python3
"""Generuje src/anchors.h (zaufane certyfikaty root) z pliku PEM.
   Uzycie: gen_anchors.py ca-bundle.pem > src/anchors.h"""
import re, sys
from cryptography import x509
from cryptography.hazmat.primitives import serialization as s
from cryptography.hazmat.primitives.asymmetric import rsa, ec

WANT = re.compile(r'ISRG Root|DigiCert|Sectigo Public Server|USERTrust|COMODO|'
                  r'GlobalSign|Amazon Root|GTS Root|Microsoft (ECC|RSA) Root')
CURVES = {'secp256r1': 'BR_EC_secp256r1', 'secp384r1': 'BR_EC_secp384r1',
          'secp521r1': 'BR_EC_secp521r1'}

def arr(name, data):
    print('static const unsigned char %s[] = {' % name)
    for i in range(0, len(data), 16):
        print('\t' + ', '.join('0x%02X' % b for b in data[i:i+16]) + ',')
    print('};')

pem = open(sys.argv[1], 'rb').read()
items = []
print('/* Plik wygenerowany przez tools/gen_anchors.py - nie edytowac. */')
for m in re.finditer(rb'-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----', pem, re.S):
    c = x509.load_pem_x509_certificate(m.group(0))
    label = c.subject.rfc4514_string()
    if not WANT.search(label):
        continue
    k, i = c.public_key(), len(items)
    if isinstance(k, rsa.RSAPublicKey):
        n = k.public_numbers()
        body = ('RSA', n.n.to_bytes((n.n.bit_length()+7)//8, 'big'),
                n.e.to_bytes((n.e.bit_length()+7)//8, 'big'))
    elif isinstance(k, ec.EllipticCurvePublicKey) and k.curve.name in CURVES:
        body = ('EC', k.public_bytes(s.Encoding.X962, s.PublicFormat.UncompressedPoint),
                CURVES[k.curve.name])
    else:
        continue
    print('/* %s */' % label.replace('*/', ''))
    arr('TA%d_DN' % i, c.subject.public_bytes())
    arr('TA%d_K' % i, body[1])
    if body[0] == 'RSA':
        arr('TA%d_E' % i, body[2])
    items.append(body)
print('#define P(x) (unsigned char *)(x), sizeof(x)')
print('static const br_x509_trust_anchor TAs[] = {')
for i, b in enumerate(items):
    if b[0] == 'RSA':
        key = '{ BR_KEYTYPE_RSA, { .rsa = { P(TA%d_K), P(TA%d_E) } } }' % (i, i)
    else:
        key = '{ BR_KEYTYPE_EC, { .ec = { %s, P(TA%d_K) } } }' % (b[2], i)
    print('\t{ { P(TA%d_DN) }, BR_X509_TA_CA, %s },' % (i, key))
print('};\n#undef P\n#define TAs_NUM %d' % len(items))
print(len(items), 'anchors', file=sys.stderr)
