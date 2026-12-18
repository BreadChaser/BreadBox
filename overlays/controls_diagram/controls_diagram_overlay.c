#include "controls_diagram_overlay.h"

const bb_controls_diagram_platform *bb_cd_io;
unsigned cd_run(const bb_controls_diagram_request *);

unsigned bb_controls_diagram_entry(const bb_overlay_imports *imports, void *arg)
{
 if(!imports || imports->abi!=BB_CONTROLS_DIAGRAM_ABI || imports->size!=sizeof(bb_controls_diagram_platform) || !imports->table || !arg)
  return UINT32_MAX;
 const bb_controls_diagram_request *request=arg;
 if(!request->services)return UINT32_MAX;
 bb_cd_io=imports->table;
 bb_cd_svc=request->services;
 cd_prepare_hotkeys(request);
 return cd_run(request);
}
