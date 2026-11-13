import sys
src, out = sys.argv[1:3]
s = open(src, encoding='utf-8').read().replace('\r\n', '\n')
parts = []
for start in ('static int hex_val(char c) {',
              'static bool form_field(const char *body, const char *name,',
              'static bool parse_key_hex(const char *in, uint8_t key[MLRS_KEY_LEN]) {'):
    i = s.index(start)
    j = s.index('\n}\n', i) + 3
    parts.append(s[i:j])
open(out, 'w', encoding='utf-8').write('/* generated from ' + src + ' */\n' + '\n'.join(parts))
print('extracted', len(parts), 'functions')
