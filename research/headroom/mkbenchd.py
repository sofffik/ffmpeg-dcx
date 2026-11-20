import io
NL = chr(10)
s = io.open('benchs.c', encoding='utf-8').read().replace(chr(13) + NL, NL)
def rep(a, b):
    global s
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)
rep('    long long total = 0;', '    long long total = 0;\n    FILE *dumpf = argc > 7 ? fopen(argv[7], "wb") : NULL;\n    float *dbuf = NULL;')
rep('            dcx_enc_init(&c, &out);\n            for (p = 0; p < 3; p++) {\n                if (key || intra) {',
    '            dcx_enc_init(&c, &out);\n            for (p = 0; p < 3; p++) {\n                if (!dbuf) dbuf = calloc((size_t)pw[0] * ph[0], sizeof(float));\n                g_dump = (p == 0 && dumpf) ? dbuf : NULL;\n                if (key || intra) {')
rep('        bad += frame_bad;', '        bad += frame_bad;\n        if (dumpf) fwrite(dbuf, sizeof(float), (size_t)pw[0] * ph[0], dumpf);')
rep('    fclose(f);', '    fclose(f);\n    if (dumpf) fclose(dumpf);\n    g_dump = NULL;')
io.open('benchd.c', 'w', encoding='utf-8', newline=NL).write(s)
print('benchd.c written')
