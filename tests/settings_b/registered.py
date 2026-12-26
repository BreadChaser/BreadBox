"""Every selectable build configuration uses the shared scope and dim policy."""
import re
from pathlib import Path
root = Path(__file__).resolve().parents[2]
registry = (root / 'apps/breadbox.mk').read_text()
ids = ' '.join(re.findall(r'^SYSTEMS\s*[:+]=\s*(.+)$', registry, re.M)).split()
assert {'ps1', 'gba', 'gb', 'nes', 'snes', 'nds'} <= set(ids)
for sid in ids:
    folder = root / 'systems' / sid
    source = (folder / f'sys_{sid}.c').read_text()
    table = re.search(rf'const bb_system_t bb_system_{sid}\s*=\s*\{{(.*?)\}};', source, re.S)[1]
    assert bool(re.search(r'\.auto_dim_off\s*=\s*true', table)) == (sid == 'ps1'), sid
    assert re.search(r'\.dim_preference\s*=\s*\w+', table), sid
    if '.settings_model' in table:
        assert any('*' in f.read_text() and '->scope_switch=' in f.read_text()
                   for f in folder.glob('*settings*.c')), sid
    else:
        assert '.settings_profile=settings_profile' in table and 'BB_PROFILE_DIM_ROW' in source, sid
shell = (root / 'app/settings/settings_ui.c').read_text()
assert 'scope_keys(s,keys,false)' in shell and 'scope_bind(s,false)' in shell
assert 'bb_scope_draw()' in (root / 'app/ui/components/settings_ui.inc').read_text()
assert 'bb_scope_draw()' in (root / 'app/ui/controls_diagram_port.c').read_text()
# The diagram substitute in the file tests must receive the same running
# profile as the Pause card dispatches on a cartridge.
pause = (root / 'app/ui/bb_pause.c').read_text()
assert re.search(r'case K_CONTROLS:\s*if\(bb_controls_ui\(&bb_active_controls,\s*true\)\)', pause)
print('Scope and auto-dim adapters verified for', *ids)
