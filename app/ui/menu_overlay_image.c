/* Minimal portable fixed-VA sealed image validator, payload reader, and loader core.
 * Shared by boot-loaded resident module and transient menu overlays. GPL-2.0-or-later. */
#include <string.h>
#include "fixed_loader.h"
#include "cold_code.h"

PSX3D_COLD bb_overlay_status bb_fixed_check_header(const bb_overlay_header *header, size_t bytes,
                                                   const bb_fixed_image_spec *spec)
{
 if(!header || !spec || !spec->app_id || bytes < sizeof(*header))
  return BB_OVERLAY_IO;
 if(header->magic != BB_OVERLAY_MAGIC || header->format != BB_OVERLAY_FORMAT)
  return BB_OVERLAY_FORMAT_ERROR;
 /* The resident overlay caller supplies only the original spec fields.
  * Transient images always require zero flags, regardless of stack contents. */
 if(spec->base == BB_OVERLAY_BASE || spec->defines_hash == 0u) {
  if(header->flags != 0u)
   return BB_OVERLAY_FORMAT_ERROR;
 } else if(header->flags != spec->defines_hash) {
  return BB_OVERLAY_DEFINES;
 }
 if(header->abi != spec->abi || header->import_bytes != spec->import_bytes || spec->import_bytes == 0)
  return BB_OVERLAY_ABI_ERROR;
 if(header->tag != spec->tag)
  return BB_OVERLAY_TAG;
 static const uint8_t unstamped[BB_CORE_BLOB_ID_BYTES];
 if(memcmp(spec->app_id, unstamped, sizeof(unstamped)) == 0 ||
    memcmp(header->app_id, spec->app_id, sizeof(unstamped)) != 0)
  return BB_OVERLAY_APP;

 uint32_t base = spec->base;
 size_t limit = spec->slot_limit;
 uint32_t entry = header->entry & ~1u;
 unsigned instruction_bytes = (header->entry & 1u) ? 2u : 4u;
 if((base & (BB_OVERLAY_PAGE_BYTES - 1u)) || limit < BB_OVERLAY_PAGE_BYTES ||
    limit > BB_FIXED_VA_MAX_BYTES || base > UINT32_MAX - (uint32_t)limit ||
    header->base != base || header->file_bytes != bytes ||
    bytes <= sizeof(*header) || bytes > header->mem_bytes || header->mem_bytes > limit ||
    header->text_end <= base + sizeof(*header) || header->text_end > base + header->file_bytes ||
    !bb_core_blob_code(header->entry, base + sizeof(*header), header->text_end) ||
    header->text_end - entry < instruction_bytes)
  return BB_OVERLAY_RANGE;

 return BB_OVERLAY_OK;
}

PSX3D_COLD bb_overlay_status bb_fixed_read_payload(const bb_overlay_header *hdr,
                                                   bb_blob_read_fn read_image, void *context,
                                                   size_t bytes, void *arena)
{
 unsigned char *image = arena;
 memcpy(image, hdr, sizeof(*hdr));
 size_t payload = bytes - sizeof(*hdr);
 unsigned char extra;
 if(read_image(context, image + sizeof(*hdr), payload) != payload ||
    read_image(context, &extra, 1) != 0) {
  memset(arena, 0, hdr->mem_bytes);
  return BB_OVERLAY_IO;
 }

 bb_overlay_header zeroed = *hdr;
 zeroed.crc = 0;
 uint32_t crc = bb_core_blob_crc(0, (const unsigned char *)&zeroed, sizeof(zeroed));
 if(bb_core_blob_crc(crc, image + sizeof(*hdr), payload) != hdr->crc) {
  memset(arena, 0, hdr->mem_bytes);
  return BB_OVERLAY_CRC;
 }
 memset(image + bytes, 0, hdr->mem_bytes - bytes);
 return BB_OVERLAY_OK;
}

PSX3D_COLD bb_overlay_status bb_fixed_load_image(const bb_fixed_slot_ops *ops, void *ops_context,
                                                 bb_blob_read_fn read_image, void *read_context,
                                                 size_t file_bytes, const bb_fixed_image_spec *spec,
                                                 bb_fixed_loaded *out)
{
 if(!ops || !ops->commit || !ops->publish || !ops->release || !read_image || !spec || !out)
  return BB_OVERLAY_UNAVAILABLE;

 bb_overlay_header header;
 if(file_bytes < sizeof(header) || file_bytes > spec->slot_limit ||
    read_image(read_context, &header, sizeof(header)) != sizeof(header))
  return BB_OVERLAY_IO;
 out->got_defines_hash = header.flags;

 bb_overlay_status status = bb_fixed_check_header(&header, file_bytes, spec);
 if(status != BB_OVERLAY_OK)
  return status;

 size_t slot_bytes = bb_overlay_align_page(header.mem_bytes);
 if(slot_bytes > spec->slot_limit)
  return BB_OVERLAY_RANGE;

 void *memory = ops->commit(ops_context, spec->base, slot_bytes);
 if(!memory)
  return BB_OVERLAY_UNAVAILABLE;

 status = bb_fixed_read_payload(&header, read_image, read_context, file_bytes, memory);
 if(status == BB_OVERLAY_OK) {
  size_t code_bytes = bb_overlay_align_page((size_t)(header.text_end - header.base));
  if(code_bytes == 0 || code_bytes > slot_bytes ||
     !ops->publish(ops_context, spec->base, code_bytes)) {
   status = BB_OVERLAY_UNAVAILABLE;
  } else {
   out->entry = (uintptr_t)header.entry;
   out->slot_bytes = slot_bytes;
   out->code_bytes = code_bytes;
   return BB_OVERLAY_OK;
  }
 }
 if(!ops->release(ops_context, spec->base, slot_bytes))
  return BB_OVERLAY_RELEASE_FAILED;
 return status;
}
