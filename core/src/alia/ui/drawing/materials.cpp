#include <alia/abi/prelude.h>
#include <alia/abi/ui/drawing/materials.h>

#include <alia/ui/system/object.h>

extern "C" {

alia_draw_material_id
alia_material_alloc_ids(alia_ui_system* system, uint32_t count)
{
    alia_draw_material_id const start_id = system->next_material_id;
    system->next_material_id
        = static_cast<alia_draw_material_id>(start_id + count);
    return start_id;
}

} // extern "C"
