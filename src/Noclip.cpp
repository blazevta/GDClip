#include "Noclip.hpp"
#include <Eclipse/config.hpp>
#include <Geode/Geode.hpp>
#include <optional>

using namespace geode::prelude;

namespace gdclip {
    namespace {
        bool megaHackNoclip() {
            HMODULE dll = GetModuleHandleW(L"absolllute.megahack.dll");
            if (!dll)
                dll = GetModuleHandleW(L"absolllute.hackmega.dll");
            if (!dll)
                return false;

            using TagFor = std::optional<size_t> (*)(std::string const&);
            using IsEnabled = bool (*)(std::string const&);
            static auto tagFor = (TagFor)GetProcAddress(
                dll, "?tagFor@extensions@hackpro@@YA?AV?$optional@VTag@hackpro@@@std@@AEBV?$basic_string@DU?$"
                     "char_traits@D@std@@V?$allocator@D@2@@4@@Z"
            );
            static auto isEnabled = (IsEnabled)GetProcAddress(
                dll, "?isHackEnabled@extensions@hackpro@@YA_NAEBV?$basic_string@DU?$char_traits@D@std@@V?$"
                     "allocator@D@2@@std@@@Z"
            );

            static std::string const id = "LEVEL/NOCLIP/HACK_NOCLIP";
            return tagFor && isEnabled && tagFor(id) && isEnabled(id);
        }

        bool qolmodNoclip() {
            auto mod = Loader::get()->getLoadedMod("thesillydoggo.qolmod");
            return mod && mod->getSavedValue<bool>("noclip_enabled");
        }
    }

    bool noclipOn() {
        return eclipse::config::getInternal<bool>("player.noclip", false) || megaHackNoclip() ||
               qolmodNoclip();
    }
}
