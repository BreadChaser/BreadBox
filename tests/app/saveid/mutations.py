#!/usr/bin/env python3
# Each deliberate break of saveid.c must make the save-name suite fail.
import os, subprocess, sys, tempfile
root = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
os.chdir(root)
src = open('systems/ps1/saveid.c').read()
muts = {
 'size ignored': ('		return r->size == cur.size || (serial[0] && rec_has(r, serial));', '		return true;'),
 'serial rescue gone': ('		return r->size == cur.size || (serial[0] && rec_has(r, serial));', '		return r->size == cur.size;'),
 'disc 1 serial ignored': ('	if (serial[0] && cur.first && r->first[0] && strcmp(r->first, serial))', '	if (0)'),
 'no record written': ('	if (dirty && rec_write(name, r))', '	if (0 && rec_write(name, r))'),
 'no alias before load': ('		aliases(alias_by_size, cur.name);', '		(void)0;'),
 'browser ignores library': ('		const game_t *g = library_game_of(path);', '		const game_t *g = NULL;'),
 'no playlist lookup': ("			if ((!strcasecmp(e, \".m3u\") || (here && !strcasecmp(e, \".cue\"))) && list_each(g->discs[d], names_want, &f))", '			if (0)'),
 'no disc 1 sibling': ('			if (disc_no(b) > 1) {', '			if (0) {'),
 'cue size not data': ('		if (!strcasecmp(e, ".m3u") || !strcasecmp(e, ".cue")) {', '		if (!strcasecmp(e, ".m3u")) {'),
 'taken alias reused': ('			continue;   // taken by yet another game', '			;'),
 'case-sensitive names': ('		if (strcasecmp(g->cover_key, cur.base) || !g->ndiscs)', '		if (strcmp(g->cover_key, cur.base) || !g->ndiscs)'),
 'unknown size is same': ('	if (serial[0] && r->nserials)   // a size unknown: the serials still tell\n		return rec_has(r, serial);', ''),
 'short read is absent': ('	return good && at == 4 ? REC_VALID : REC_BAD;', '	return REC_VALID;'),
 'cut after the size': ('	return good && at == 4 ? REC_VALID : REC_BAD;', '	return good && at >= 3 ? REC_VALID : REC_BAD;'),
 'any stamp': ('			good = !strcmp(line, "# BreadBox: the game these saves belong to") ||', '			good = line[0] == \'#\' ||'),
 'record bytes not compared': ('		good = n >= 0 && (size_t)n == got && !memcmp(canon, raw, got);', '		good = n >= 0;'),
 # the refusal's four steps, written twice (the release branch and the folder build's saveid_refuse): no leading
 # indentation, so each mutant breaks both copies and either build's suite must catch it
 'refusal keeps the replay': ('clip_close();                            // a replay', '(void)0;                            // a replay'),
 'refusal keeps real name': ('snprintf(cur.name, sizeof(cur.name), "%s [?]", cur.base);', '(void)0;'),
 'refusal not told': ('dev_game_refused(saveid_refusal_text);   // a remote load', '(void)0;   // a remote load'),
 'refusal played': ('bb_continue_went_back();                 // nothing was played', '(void)0;                 // nothing was played'),
 'preflight reuses itself': ('	prepared.ready = false;   // always read afresh here', '	(void)0;'),
 'preflight cache stale': ('	bool same = prepared.ready && !strcmp(prepared.path, path) && !strcmp(prepared.base, base ? base : "");', '	bool same = prepared.ready;'),
 'unwritten record silent': ('		saveid_unrecorded = true;   // the next game', '		(void)0;   // the next game'),
 'fake serial is real': ('	if (n != 9 || (in && *in) || !strcmp(out, "SLUS99999"))', '	if (n != 9 || (in && *in))'),
 'always adopt': ('		mine = !(legacy && card_of_others(serial) && n < cur.twins);', '		mine = true;'),
 'never last claimant': ('		mine = !(legacy && card_of_others(serial) && n < cur.twins);', '		mine = !(legacy && card_of_others(serial));'),
 'fallback refused': ('	if (seen_bad) return false;\n	*created = !r.ok;\n	*chosen = r;\n	return true;\n}', '	return false;\n}'),
 'owner settings before load': ('	saveid_provisional = saveid_unreadable ||', '	saveid_provisional = false &&'),
 'card before the names': ('		int n = legacy ? aliases(NULL, NULL) : 0;\n		if (seen_bad) return false;\n		mine = !(legacy && card_of_others(serial) && n < cur.twins);', '		mine = !(legacy && card_of_others(serial) && aliases(NULL, NULL) < cur.twins);\n		if (seen_bad) return false;'),
 'bad read not refused': ('		seen_bad = true;\n		log_printf("saves: could not read', '		log_printf("saves: could not read'),
 'listing error is no names': ('		seen_bad = true;\n		return -1;', '		return 0;'),
 'listing cut short is complete': ('	if (!de && errno) {   // a read error part way', '	if (0) {   // a read error part way'),
 'post-load refusal ignored': ('	if (saveid_unreadable || !decide(serial, final, &r, created, &empty_mine, &empty_rec)) {',
    '	if (saveid_unreadable || (!decide(serial, final, &r, created, &empty_mine, &empty_rec) && 0)) {'),
 'disc taken verbatim':      ('	return !strcmp(d, v);\n}', '	return true;\n}'),
 'serial of any letters':    ('	return s[0] && !strcmp(s, v);', '	return v[0] != 0;'),
 'empty name chosen':        ('	if (mine && cur.base[0]) {', '	if (mine) {'),
 'empty name not claimed':   ('		rec_claim(cur.base, &empty_rec, serial);   // before', '		(void)0;   // before'),
 'own names after a cut one': ('		rec_read(try_, &r);\n		if (seen_bad) return false;', '		rec_read(try_, &r);\n		if (seen_bad) { seen_bad = false; continue; }'),
 'stream error ignored': ('	bool error = ferror(f) != 0;', '	bool error = false;'),
 'close error ignored': ('	if (fclose(f))\n		error = true;\n	if (error)', '	fclose(f);\n	if (error)'),
 'open error is absent': ('		return errno == EFBIG ? REC_BAD : errno == ENOENT && safe_name(path, NULL) == SAFE_NAME_ABSENT ? REC_ABSENT : REC_ERROR;', '		return REC_ABSENT;'),
 'read error decides': ('	if (at == REC_ERROR) {\n		seen_bad = true;', '	if (at == REC_ERROR) {\n		(void)0;'),
 'incomplete is absent': ('		r->incomplete = true;\n		r->moved = moved;', '		r->incomplete = false;\n		r->moved = moved;'),
 'incomplete used': ('	if (r->incomplete) {\n		seen_bad = true;', '	if (0) {\n		seen_bad = true;'),
 'passed over refuses': ('	if (r->incomplete && r->moved)\n		rec_used(r, name);', '	if (r->incomplete)\n		rec_used(r, name);'),
 'moved .bak passed': ('	if (r->incomplete && r->moved)\n		rec_used(r, name);', '	if (0)\n		rec_used(r, name);'),
 'backup not recovered': ('			else if (!rename(bak, path)) {', '			else if (0) {'),
 'recovery keeps the tmp': ('				remove(tmp);\n				at = rec_parse(path, r);', '				at = rec_parse(path, r);'),
 'incomplete .bak promoted': ('		} else if (b != REC_ABSENT) {\n			at = b;', '		} else if (b != REC_ABSENT) {\n			rename(bak, path);\n			at = b;'),
 'trunk reader differs': ('		if (!strcmp(line, "size"))\n			r->size = strtoll(eq, NULL, 10);\n		else if (!strcmp(line, "first"))', '		if (!strcmp(line, "size"))\n			r->size = 0;\n		else if (!strcmp(line, "first"))'),
 'size name used at once': ('		size_name_incomplete = r.incomplete;', '		size_name_incomplete = r.incomplete;\n		rec_used(&r, name);'),
 'claimed while deciding': ('		rec_used(&r, try_);\n		if (seen_bad) return false;\n		snprintf(final', '		rec_claim(try_, &r, serial);\n		rec_used(&r, try_);\n		if (seen_bad) return false;\n		snprintf(final'),
}
tmp = tempfile.mkdtemp()
missed = 0
inc = ['-Itests/app/host', '-Icore/deps/libretro-common/include', '-Iapp/ui', '-Iinclude/breadbox', '-Iplatform/3ds', '-Isystems/ps1']
trunk_src = os.path.abspath('tests/app/saveid/saveid_reference.c')   # checked-in reference implementation
def side(name, source):
    subprocess.run(['cc', '-std=gnu11', '-g', '-O1', '-w', '-D_GNU_SOURCE', *inc, '-DSIDE=' + name, '-DSIDE_SOURCE="' + source + '"',
        '-c', 'tests/app/saveid/diff_side.c', '-o', tmp + '/' + name + '.o'], check=True)
side('trunk', trunk_src)
subprocess.run(['cc', '-std=gnu11', '-g', '-O1', '-w', *inc, '-c', 'tests/app/saveid/differential.c', '-o', tmp + '/diff.o'], check=True)
def differential(source):
    side('branch', source)
    subprocess.run(['cc', '-g', tmp + '/diff.o', tmp + '/trunk.o', tmp + '/branch.o', 'app/ui/safefile.c', 'app/services/bb_paths.c', *inc, '-w', '-o', tmp + '/d'], check=True)
    return subprocess.run([tmp + '/d'], capture_output=True, text=True, cwd=tmp).returncode
for name, (a, b) in muts.items():
    assert a in src, name
    os.makedirs(tmp + '/src', exist_ok=True)
    open(tmp + '/src/saveid.c', 'w').write(src.replace(a, b))
    # the suite includes the source by its repo path: point it at the mutated copy
    check = open('tests/app/saveid/check.c').read().replace('#include "../../../systems/ps1/saveid.c"', '#include "saveid.c"')
    open(tmp + '/src/check.c', 'w').write(check)
    r = subprocess.run(['cc', '-std=gnu11', '-w', '-g', '-I' + tmp + '/src', *inc, tmp + '/src/check.c',
        'app/ui/safefile.c', 'app/services/bb_paths.c', '-o', tmp + '/t'], capture_output=True, text=True)
    if r.returncode:
        print(name, 'BUILD FAIL', r.stderr[:300]); missed += 1; continue
    caught = subprocess.run([tmp + '/t'], capture_output=True, text=True).returncode != 0
    if not caught:   # the same mutant against trunk (differential.c)
        caught = differential(tmp + '/src/saveid.c') != 0
    print(f"{name:26s} {'caught' if caught else 'MISSED'}")
    missed += not caught
print(f"saveid mutations: {len(muts) - missed}/{len(muts)} caught")
sys.exit(1 if missed else 0)
