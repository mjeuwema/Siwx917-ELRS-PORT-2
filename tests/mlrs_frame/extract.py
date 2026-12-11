"""Extract the mLRS downlink frame layout code from mlrs_ota.cpp for the host test."""
import re
import sys

t = open(sys.argv[1], encoding='utf-8').read().replace('\r\n', '\n')
out = []
for name in ('FRAME_TX_RX_LEN', 'FRAME_RX_PAYLOAD_LEN', 'FRAME_RX_PAYLOAD_MAX',
             'FRAME_RX_PAYLOAD_FLRC_24', 'FRAME_RX_LEN_MAX', 'FRAME_RX_AAD_LEN',
             'FRAME_GCM_TAG_LEN'):
    m = re.search(r'^#define %s .*$' % name, t, re.M)
    assert m, name
    out.append(m.group(0))
# Bitfield packing differs between MSVC and the ARM compiler: the status
# word is a 5-byte stand-in here, and its length field is checked by a
# static_assert in mlrs_ota.cpp (rx_plen_selfcheck) on the target compiler.
out.append('struct tRxFrameStatus { uint8_t b[5]; };')
m = re.search(r'PACKED\(typedef struct \{\n  uint16_t sync_word;\n  tRxFrameStatus status;.*?\}\)\ntRxFrame;', t, re.S)
assert m, 'tRxFrame'
out.append(m.group(0))
a = t.index('static_assert(sizeof(tRxFrame) == FRAME_RX_LEN_MAX')
b = t.index('/* Payload length: 7 bits')
out.append(t[a:b])
open(sys.argv[2], 'w', encoding='utf-8', newline='\n').write('\n\n'.join(out) + '\n')
print('extracted')
