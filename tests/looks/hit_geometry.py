"""Build the production shelf hit geometry for recording-renderer tests."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'look_equivalence'))
from extract import function
root=Path(__file__).resolve().parents[2]
src=(root/'app/ui/library_touch.c').read_text()
card=(root/'app/ui/shelf_card.c').read_text()
print('#define X0 40.0f')
print('#include "ui_card_slide.h"')
print('#define shelf_scene_category_scroll() 0.0f')
# the game card's letter targets (shelf_card.c)
for name in ('shelf_card_letters_on','letters_of','letter_cell','shelf_card_letter_hit'):
 print(function(card,name))
for name in ('bb_library_strip_length','shelf_scene_strip_position','shelf_scene_strip_hit','shelf_scene_card_hit','shelf_room_letter_hit'):
 print(function(src,name))
