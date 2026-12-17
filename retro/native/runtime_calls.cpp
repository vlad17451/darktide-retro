#include <reshade_api.hpp>

namespace api = reshade::api;

extern "C" uint64_t retro_resource_from_view(api::device *device, uint64_t view)
{
    return device->get_resource_from_view({view}).handle;
}

extern "C" void retro_resource_desc(api::device *device, uint64_t resource, api::resource_desc *desc)
{
    *desc = device->get_resource_desc({resource});
}

extern "C" uint32_t retro_view_format(api::device *device, uint64_t view)
{
    return static_cast<uint32_t>(device->get_resource_view_desc({view}).format);
}

extern "C" uint64_t retro_uniform(api::effect_runtime *runtime, const char *effect, const char *name)
{
    return runtime->find_uniform_variable(effect, name).handle;
}
