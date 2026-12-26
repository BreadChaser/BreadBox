/* Synchronous menu overlay reader and transaction runner (Layer 2: moves into
 * the boot-loaded resident module once it exists). GPL-2.0-or-later. */
#include <string.h>
#include "menu_overlay.h"
#include "cold_code.h"

PSX3D_COLD void bb_overlay_clear(void *arena, size_t bytes)
{
 memset(arena, 0, bytes);
}

PSX3D_COLD bb_overlay_status bb_overlay_read(bb_blob_read_fn read_image, void *context, size_t bytes,
                                             void *arena, uint32_t base, size_t slot_bytes,
                                             uint32_t tag, uint32_t abi, uint32_t import_bytes,
                                             const uint8_t *app_id, bb_overlay_header *header_out)
{
 bb_overlay_header header;
 if(!arena || !read_image || !app_id || bytes < sizeof(header) ||
    read_image(context, &header, sizeof(header)) != sizeof(header))
  return BB_OVERLAY_IO;
 const bb_fixed_image_spec spec = {base, slot_bytes, tag, abi, import_bytes, app_id, 0u};
 bb_overlay_status status = bb_fixed_check_header(&header, bytes, &spec);
 if(status != BB_OVERLAY_OK)
  return status;
 status = bb_fixed_read_payload(&header, read_image, context, bytes, arena);
 if(status == BB_OVERLAY_OK && header_out)
  *header_out = header;
 return status;
}

PSX3D_COLD bb_overlay_status bb_overlay_run(const bb_overlay_slot_ops *slot, void *slot_context,
                                            bb_blob_read_fn read_image, void *read_context,
                                            size_t bytes, size_t slot_bytes, uint32_t base,
                                            uint32_t tag, const uint8_t *app_id,
                                            const bb_overlay_imports *imports, void *arg,
                                            unsigned *result)
{
 if(!slot || !slot->commit || !slot->protect || !slot->publish || !slot->release ||
    !imports || !imports->table || imports->size == 0 ||
    slot_bytes < BB_OVERLAY_PAGE_BYTES || slot_bytes > BB_OVERLAY_SLOT_BYTES ||
    (slot_bytes & (BB_OVERLAY_PAGE_BYTES - 1u)))
  return BB_OVERLAY_UNAVAILABLE;

 void *memory = slot->commit(slot_context, slot_bytes);
 if(!memory)
  return BB_OVERLAY_UNAVAILABLE;

 bb_overlay_header header;
 bb_overlay_status status = bb_overlay_read(read_image, read_context, bytes, memory, base,
                                            slot_bytes, tag, imports->abi, imports->size,
                                            app_id, &header);
 unsigned value = 0;
 if(status == BB_OVERLAY_OK) {
  /* Snapshot code span and entry before publishing so cleanup never trusts overlay memory. */
  size_t code_bytes = bb_overlay_align_page((size_t)(header.text_end - header.base));
  bb_overlay_entry entry = (bb_overlay_entry)(uintptr_t)header.entry;
  if(code_bytes == 0 || code_bytes > slot_bytes ||
     !slot->protect(slot_context, memory, code_bytes) ||
     !slot->publish(slot_context, memory, code_bytes)) {
   status = BB_OVERLAY_UNAVAILABLE;
  } else {
   value = entry(imports, arg);
  }
 }
 if(!slot->release(slot_context, memory, slot_bytes))
  return BB_OVERLAY_RELEASE_FAILED;
 if(status == BB_OVERLAY_OK && result)
  *result = value;
 return status;
}

#if !defined(__3DS__) || defined(BB_MENU_OVERLAY_TEST)
PSX3D_COLD bool bb_overlay_paused_run(const bb_overlay_slot_ops *slot, void *slot_context,
                                      bb_blob_read_fn read_image, void *read_context,
                                      size_t bytes, size_t slot_bytes, uint32_t base,
                                      uint32_t tag, const uint8_t *app_id,
                                      const bb_overlay_imports *imports, void *arg,
                                      const bb_overlay_paused_probe *probe,
                                      bb_overlay_paused_result *out)
{
 *out = (bb_overlay_paused_result){.status = BB_OVERLAY_UNAVAILABLE};
 uint32_t arena_before = 0, jit_before = 0, state_before = 0;
 uint32_t arena_after = 0, jit_after = 0, state_after = 0;
 size_t bytes_before = 0, bytes_after = 0;
 bool before_ok = probe && probe->snapshot &&
     probe->snapshot(probe->context, &arena_before, &jit_before, &state_before, &bytes_before);
 out->status = bb_overlay_run(slot, slot_context, read_image, read_context, bytes, slot_bytes,
                              base, tag, app_id, imports, arg, &out->value);
 bool after_ok = probe && probe->snapshot &&
     probe->snapshot(probe->context, &arena_after, &jit_after, &state_after, &bytes_after);
 out->snapshot_ok = before_ok && after_ok;
 out->arena_unchanged = out->snapshot_ok && arena_before == arena_after;
 out->jit_unchanged = out->snapshot_ok && jit_before == jit_after;
 out->state_unchanged = out->snapshot_ok && bytes_before == bytes_after && state_before == state_after;
 out->state_bytes = bytes_after;
 return out->snapshot_ok && out->arena_unchanged && out->jit_unchanged && out->state_unchanged;
}
#endif
