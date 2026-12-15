#include "materials.hpp"
#include "mod_order.hpp"

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon, HMODULE host)
{
    return activate(addon, host, "facets", surfaces, retro::enabled());
}

extern "C" BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID)
{
    return TRUE;
}
