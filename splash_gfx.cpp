// What the graphical menu says of this program (the splash screen is shown by
// the builds that do not start from pico-bootLoader)
#include "menu_gfx.h"
#if FRENS_GFX_MENU
#include "repo_code.h"
#include "splash_picture.h" // from art/, see CMakeLists.txt
#include "meta_code.h"
extern "C" {
#include "core/machine.h"
}

void splashPage(MenuGfx::Splash &page)
{
    static const MenuGfx::Credit credits[] = {
#if HC_ZX
        {"After pico-zxspectrum by", "@fruit-bat"},
        {"Z80 core", "MAME, its authors"},
        {"Spectrum ROMs", "(C) Amstrad"},
#else
        {"Based on", "MAME, its authors"},
#endif
        {"Emulator", "@SolverTwins"},
        {"Menu system & SD card", "@frenskefrens"},
        {"HDMI driver", "@shuichi_takano"},
        {"NES/WII controllers", "@PaintYourDragon"},
        {nullptr, "@adafruit"},
    };
    page.title = hc_name + 5; // without the "pico-", which would not fit
    page.subtitle = "Home computers for RP2350";
    page.picture = &splashPicture;
    page.clip = &splashPictureClip;
    page.credits = credits;
    page.creditCount = sizeof(credits) / sizeof(credits[0]);
    page.link = "github.com/SolverTwins/pico-bootLoader-extra";
    page.metadata = &metaCode;
    page.repo = &repoCode;
}
#endif
