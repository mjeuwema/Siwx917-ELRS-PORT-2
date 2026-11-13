import sys
src, gcm, out = sys.argv[1:4]
s = open(src, encoding='utf-8').read().replace('\r\n', '\n')
g = open(gcm, encoding='utf-8').read().replace('\r\n', '\n')


def between(text, start, end_marker, include_end=True):
    i = text.index(start)
    j = text.index(end_marker, i)
    return text[i:j + (len(end_marker) if include_end else 0)]


defs = between(s, '#define MLRS_GCM_CTR_BOOT_GAP', '#define MLRS_GCM_CTR_RETRY_MS 5000U')
vars_ = between(s, 'static uint64_t g_send_counter = 1;', 'static uint32_t g_ctr_tx_blocked = 0;')
# from u32_le up to and including mlrs_ctr_service
funcs = between(s, 'static uint32_t u32_le(const uint8_t *p) {', '\n}\n', include_end=True)
i = s.index('static uint32_t u32_le(const uint8_t *p) {')
j = s.index('static void mlrs_ctr_service() {', i)
k = s.index('\n}\n', j) + 3
funcs = s[i:k]
iv = between(g, 'void mlrs_gcm_make_iv(const mlrs_gcm_ctx_t *ctx', '\n}\n') + '\n' + \
    between(g, 'void mlrs_gcm_make_iv48(', '\n}\n')
open(out, 'w', encoding='utf-8').write(
    '/* generated from ' + src + ' */\n' + defs + '\n' + vars_ + '\n' + funcs + '\n' + iv + '\n')
print('extracted', len(funcs), 'chars')
