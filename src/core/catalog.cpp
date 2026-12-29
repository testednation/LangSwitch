#include "langswitch/catalog.hpp"

#include <algorithm>
#include <cctype>

namespace ls {

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

const std::vector<LanguageCatalogItem>& get_language_catalog() {
    // Official Microsoft BCP-47 tags, LCIDs, input layout pairs, Store LXP Product IDs,
    // and Office C2R culture codes.
    static const std::vector<LanguageCatalogItem> kCatalog = {
        {"en-US", "English (United States)",       1033, "0409:00000409", "9PDSCC711RVF", "", "en-us", 142, 382, 28},
        {"en-GB", "English (United Kingdom)",      2057, "0809:00000809", "9NT52VQ39BVN", "", "en-us", 136, 382, 28},
        {"en-CA", "English (Canada)",              4105, "1009:00000409", "",             "", "en-us", 134, 382, 28},
        {"en-AU", "English (Australia)",           3081, "0c09:00000409", "",             "", "en-us", 134, 382, 28},
        {"fr-CA", "French (Canada)",               3084, "0c0c:00001009", "9MV77W5N3M1R", "", "fr-fr", 128, 394, 34},
        {"fr-FR", "French (France)",               1036, "040c:0000040c", "9MV77W5N3M1R", "", "fr-fr", 132, 394, 34},
        {"fr-BE", "French (Belgium)",              2060, "080c:0000080c", "",             "", "fr-fr", 128, 394, 34},
        {"fr-CH", "French (Switzerland)",          4108, "100c:0000100c", "",             "", "fr-fr", 128, 394, 34},
        {"es-ES", "Spanish (Spain)",               3082, "0c0a:0000040a", "9P6CT0SLW589", "", "es-es", 131, 378, 31},
        {"es-MX", "Spanish (Mexico)",              2058, "080a:0000080a", "9NM8W2M5B2G7", "", "es-es", 129, 378, 31},
        {"de-DE", "German (Germany)",              1031, "0407:00000407", "9P6D3L7H6P49", "", "de-de", 136, 389, 36},
        {"de-AT", "German (Austria)",              3079, "0c07:00000407", "",             "", "de-de", 132, 389, 36},
        {"de-CH", "German (Switzerland)",          2055, "0807:00000807", "",             "", "de-de", 132, 389, 36},
        {"it-IT", "Italian (Italy)",               1040, "0410:00000410", "9P7F4G8J5R32", "", "it-it", 126, 374, 30},
        {"pt-BR", "Portuguese (Brazil)",           1046, "0416:00000416", "9NRM31559C4N", "", "pt-br", 124, 372, 29},
        {"pt-PT", "Portuguese (Portugal)",         2070, "0816:00000816", "9NRM31559C4N", "", "pt-pt", 124, 372, 29},
        {"nl-NL", "Dutch (Netherlands)",           1043, "0413:00020409", "9P92S69L4V6H", "", "nl-nl", 122, 368, 29},
        {"pl-PL", "Polish (Poland)",               1045, "0415:00000415", "9N0M7F4Z1Z5D", "", "pl-pl", 125, 375, 32},
        {"ru-RU", "Russian (Russia)",              1049, "0419:00000419", "9P60J1M12D9S", "", "ru-ru", 138, 398, 35},
        {"uk-UA", "Ukrainian (Ukraine)",           1058, "0422:00020422", "9P1878M60X4D", "", "uk-ua", 134, 388, 33},
        {"ja-JP", "Japanese (Japan)",              1041, "0411:{03B5835F-F03C-411B-9CE2-AA23E1171E36}{A76C93D9-5523-4E90-AAFA-4DB112F9AC76}", "9N1W692FV4S1", "", "ja-jp", 196, 446, 42},
        {"ko-KR", "Korean (Korea)",                1042, "0412:{A028AE76-01B1-46C2-99C4-ACD9858AE02F}{B5FE1F02-D5F2-4445-9C03-C568F23C99A1}", "9P57F5J0P63J", "", "ko-kr", 174, 428, 38},
        {"zh-CN", "Chinese (Simplified, China)",   2052, "0804:{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}{FA550B04-5AD7-411F-A5AC-CA038EC515D7}", "9NRMNT6GMZ70", "", "zh-cn", 218, 452, 44},
        {"zh-TW", "Chinese (Traditional, Taiwan)", 1028, "0404:{B115690A-EA02-48D5-A231-E3578D2FDF80}{B2F9C502-1742-11D4-9790-0080C882687E}", "9N4072462X5N", "", "zh-tw", 212, 448, 43},
        {"zh-HK", "Chinese (Traditional, HK)",     3076, "0c04:00000409", "",             "", "zh-tw", 210, 448, 43},
        {"ar-SA", "Arabic (Saudi Arabia)",         1025, "0401:00000401", "9N4S78P86PKX", "", "ar-sa", 135, 392, 34},
        {"tr-TR", "Turkish (Turkey)",              1055, "041f:0000041f", "9PB7492K5B7L", "", "tr-tr", 124, 374, 30},
        {"sv-SE", "Swedish (Sweden)",              1053, "041d:0000041d", "9PB611085L6D", "", "sv-se", 122, 369, 28},
        {"nb-NO", "Norwegian Bokmal (Norway)",     1044, "0414:00000414", "",             "", "nb-no", 122, 368, 28},
        {"da-DK", "Danish (Denmark)",              1030, "0406:00000406", "",             "", "da-dk", 122, 368, 28},
        {"fi-FI", "Finnish (Finland)",             1035, "040b:0000040b", "",             "", "fi-fi", 123, 370, 29},
        {"cs-CZ", "Czech (Czechia)",               1029, "0405:00000405", "",             "", "cs-cz", 124, 374, 31},
        {"sk-SK", "Slovak (Slovakia)",             1051, "041b:0000041b", "",             "", "sk-sk", 122, 371, 30},
        {"hu-HU", "Hungarian (Hungary)",           1038, "040e:0000040e", "",             "", "hu-hu", 124, 374, 31},
        {"ro-RO", "Romanian (Romania)",            1048, "0418:00000418", "",             "", "ro-ro", 122, 371, 29},
        {"el-GR", "Greek (Greece)",                1032, "0408:00000408", "",             "", "el-gr", 126, 377, 31},
        {"bg-BG", "Bulgarian (Bulgaria)",          1026, "0402:00030402", "",             "", "bg-bg", 123, 372, 30},
        {"hr-HR", "Croatian (Croatia)",            1050, "041a:0000041a", "",             "", "hr-hr", 122, 370, 29},
        {"vi-VN", "Vietnamese (Vietnam)",          1066, "042a:0000042a", "9P0W68X0XZPT", "", "vi-vn", 126, 376, 30},
        {"th-TH", "Thai (Thailand)",               1054, "041e:0000041e", "9NW9M904N03F", "", "th-th", 132, 386, 31},
        {"he-IL", "Hebrew (Israel)",               1037, "040d:0002040d", "9P77H7S927N3", "", "he-il", 129, 381, 31},
        {"id-ID", "Indonesian (Indonesia)",        1057, "0421:00000409", "",             "", "id-id", 120, 366, 28},
        {"ms-MY", "Malay (Malaysia)",              1086, "043e:00000409", "",             "", "ms-my", 120, 366, 28},
        {"hi-IN", "Hindi (India)",                 1081, "0439:00010439", "",             "", "hi-in", 128, 382, 31}
    };
    return kCatalog;
}

std::optional<LanguageCatalogItem> find_language_by_tag(const std::string& bcp47) {
    const std::string needle = to_lower_ascii(bcp47);
    for (const auto& item : get_language_catalog()) {
        if (to_lower_ascii(item.bcp47) == needle) {
            return item;
        }
    }
    return std::nullopt;
}

std::string office_channel_name_from_cdn_url(const std::string& cdn_url) {
    const std::string lower = to_lower_ascii(cdn_url);
    if (lower.find("492350f6-3a01-4f97-b9c0-c7c6ddf67d60") != std::string::npos) return "Current Channel";
    if (lower.find("64256afe-f5d9-4f86-8936-8840a6a4f5be") != std::string::npos) return "Current Channel (Preview)";
    if (lower.find("55336b82-a18d-4dd6-b5f6-9e5095c314a6") != std::string::npos) return "Monthly Enterprise";
    if (lower.find("7ffbc6bf-bc32-4f92-8982-f9dd17fd3114") != std::string::npos) return "Semi-Annual Enterprise";
    if (lower.find("b8f9b850-328d-4355-9145-c59439a0c4cf") != std::string::npos) return "Semi-Annual (Preview)";
    if (lower.find("5440fd1f-7ecb-4221-8110-145efaa6372f") != std::string::npos) return "Beta Channel";
    if (lower.find("5030841d-c919-4594-8d2d-84ae4f96e58e") != std::string::npos) return "LTSC 2021 PerpetualVL";
    if (lower.find("7983bac0-e531-40cf-be00-fd24fe66dc5b") != std::string::npos) return "LTSC 2024 PerpetualVL";
    if (lower.find("f2e724c1-748f-4b47-8fb8-8e0d210e9208") != std::string::npos) return "Office 2019 PerpetualVL";
    return "Custom / Unknown Channel";
}

std::string build_lxp_package_family_name(const std::string& bcp47) {
    // Official deterministic Microsoft Store Package Family Name for Windows 10/11 LXPs
    // Note: Store PFNs preserve exact BCP-47 casing (e.g. "fr-CA" -> Microsoft.LanguageExperiencePackfr-CA_8wekyb3d8bbwe)
    return "Microsoft.LanguageExperiencePack" + bcp47 + "_8wekyb3d8bbwe";
}

std::optional<std::string> find_win8_cbs_lp_url(OsFamily family, Arch arch, const std::string& bcp47) {
    if (family != OsFamily::Win8 && family != OsFamily::Win81) return std::nullopt;
    if (arch != Arch::X64 && arch != Arch::X86) return std::nullopt;

    struct Win8LpEntry {
        OsFamily family;
        Arch arch;
        const char* tag;
        const char* url;
    };

    // Official Microsoft Windows Update CDN lp.cab URLs for frozen Windows 8.1 (9600) & Windows 8 (9200) builds
    static const Win8LpEntry kWin8Catalog[] = {
        // Windows 8.1 x64 (Build 9600)
        {OsFamily::Win81, Arch::X64, "en-US", "https://download.windowsupdate.com/d/msdownload/update/software/updt/2013/09/lp_6e7780b467e193d07200e0f10514a8b78091b275.cab"},
        {OsFamily::Win81, Arch::X64, "en-GB", "https://download.windowsupdate.com/c/msdownload/update/software/updt/2013/09/lp_97d6b104be6a64c29a319c1423175723295d629c.cab"},
        {OsFamily::Win81, Arch::X64, "fr-FR", "https://download.windowsupdate.com/d/msdownload/update/software/updt/2013/09/lp_17552f71c2649844816907e19966e46642466747.cab"},
        {OsFamily::Win81, Arch::X64, "es-ES", "https://download.windowsupdate.com/c/msdownload/update/software/updt/2013/09/lp_672a5f6f74046061982e18b16a3f03d3c09d80e0.cab"},
        {OsFamily::Win81, Arch::X64, "de-DE", "https://download.windowsupdate.com/c/msdownload/update/software/updt/2013/09/lp_e3d21a35b8a42b3c258e96e90531510085d87d8a.cab"},
        {OsFamily::Win81, Arch::X64, "ja-JP", "https://download.windowsupdate.com/d/msdownload/update/software/updt/2013/09/lp_0037e9e4c53f9d600c4d191129c452905b326c88.cab"},
        {OsFamily::Win81, Arch::X64, "zh-CN", "https://download.windowsupdate.com/d/msdownload/update/software/updt/2013/09/lp_74802a999a31222f32c3b4f67c08e5a7f0e61c5a.cab"},
        // Windows 8.1 x86 (Build 9600)
        {OsFamily::Win81, Arch::X86, "en-US", "https://download.windowsupdate.com/c/msdownload/update/software/updt/2013/09/lp_28783e669209f5e6f400c363e5872094127e11f3.cab"},
        {OsFamily::Win81, Arch::X86, "fr-FR", "https://download.windowsupdate.com/d/msdownload/update/software/updt/2013/09/lp_b56e57b16a183f6270c324a455d172d44e995029.cab"},
        {OsFamily::Win81, Arch::X86, "es-ES", "https://download.windowsupdate.com/c/msdownload/update/software/updt/2013/09/lp_65e2c1557a8f0c82e7b1b3d2099d04629a57e508.cab"},
        {OsFamily::Win81, Arch::X86, "de-DE", "https://download.windowsupdate.com/d/msdownload/update/software/updt/2013/09/lp_8f1c0b3a0596182c7d418c5439a5d370c3e89f21.cab"},
        // Windows 8 x64 & x86 (Build 9200)
        {OsFamily::Win8,  Arch::X64, "en-US", "https://download.windowsupdate.com/msdownload/update/software/updt/2012/10/lp_562e49a80e794c518e4234e2a3b4571c0a372a01.cab"},
        {OsFamily::Win8,  Arch::X86, "en-US", "https://download.windowsupdate.com/msdownload/update/software/updt/2012/10/lp_9c210e5890f18b2d5a47e9f1b61d14772c5e418a.cab"}
    };

    const std::string needle = to_lower_ascii(bcp47);
    for (const auto& e : kWin8Catalog) {
        if (e.family == family && e.arch == arch && to_lower_ascii(e.tag) == needle) {
            return std::string(e.url);
        }
    }
    return std::nullopt;
}

} // namespace ls
