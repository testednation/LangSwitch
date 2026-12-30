#include "langswitch/advanced_features.hpp"
#include "langswitch/catalog.hpp"
#include "langswitch/i18n.hpp"
#include "langswitch/string_overlay.hpp"
#include "langswitch/sys_replace.hpp"
#include "langswitch/xml_builders.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

int main() {
    using namespace ls;

    // 1. Language catalog lookup, PFN builder, Win8/8.1 catalog (x64 & x86), and Office channel GUID detection
    auto fr = find_language_by_tag("fr-CA");
    assert(fr.has_value());
    assert(fr->lcid == 3084);
    assert(fr->office_culture == "fr-fr");
    assert(build_lxp_package_family_name("fr-CA") == "Microsoft.LanguageExperiencePackfr-CA_8wekyb3d8bbwe");
    assert(build_displaycatalog_pfn_url("Microsoft.LanguageExperiencePackfr-CA_8wekyb3d8bbwe").find("alternateId=PackageFamilyName") != std::string::npos);

    auto w81_x64 = find_win8_cbs_lp_url(OsFamily::Win81, Arch::X64, "fr-FR");
    auto w81_x86 = find_win8_cbs_lp_url(OsFamily::Win81, Arch::X86, "fr-FR");
    assert(w81_x64.has_value() && w81_x64->find("download.windowsupdate.com") != std::string::npos);
    assert(w81_x86.has_value() && w81_x86->find("download.windowsupdate.com") != std::string::npos);
    assert(*w81_x64 != *w81_x86);

    assert(office_channel_name_from_cdn_url("http://officecdn.microsoft.com/pr/492350f6-3a01-4f97-b9c0-c7c6ddf67d60") == "Current Channel");
    assert(office_channel_name_from_cdn_url("http://officecdn.microsoft.com/pr/7983bac0-e531-40cf-be00-fd24fe66dc5b") == "LTSC 2024 PerpetualVL");

    // 2. FE3 SOAP 1.2 GetCookie / SyncUpdates / CBS SyncUpdates / GetExtendedUpdateInfo2 builders & parsers
    std::string cookie_soap = build_fe3_get_cookie_soap("2026-12-28T00:00:00Z", "2026-12-28T00:05:00Z");
    assert(cookie_soap.find("GetCookie") != std::string::npos);

    std::string sample_cookie_resp = "<GetCookieResult><EncryptedData>ABC123+XYZ==</EncryptedData></GetCookieResult>";
    auto parsed_cookie = parse_fe3_cookie(sample_cookie_resp);
    assert(parsed_cookie.has_value() && *parsed_cookie == "ABC123+XYZ==");

    std::string sync_soap = build_fe3_sync_updates_soap(*parsed_cookie, "11111111-2222-3333-4444-555555555555",
                                                        "2026-12-28T00:00:00Z", "2026-12-28T00:05:00Z", 26100, Arch::X64);
    assert(sync_soap.find("FilterAppCategoryIds") != std::string::npos);
    assert(sync_soap.find("10.0.26100.0") != std::string::npos);

    std::string cbs_soap_x86 = build_fe3_cbs_lp_sync_soap(*parsed_cookie, "2026-12-28T00:00:00Z",
                                                          "2026-12-28T00:05:00Z", 19045, Arch::X86, "es-ES");
    assert(cbs_soap_x86.find("PN=Client.OS.rs2.x86") != std::string::npos);
    assert(cbs_soap_x86.find("InstallLanguage=es-ES") != std::string::npos);

    std::string sample_sync_resp =
        "<UpdateInfo><Xml>&lt;UpdateIdentity UpdateID=&quot;u1&quot; RevisionNumber=&quot;1&quot;/&gt;"
        "&lt;File FileName=&quot;Microsoft.LanguageExperiencePackfr-CA_26100.1_neutral__8wekyb3d8bbwe.appx&quot; Size=&quot;12345&quot; Digest=&quot;d1&quot;/&gt;</Xml></UpdateInfo>"
        "<UpdateInfo><Xml>&lt;UpdateIdentity UpdateID=&quot;u2&quot; RevisionNumber=&quot;2&quot;/&gt;"
        "&lt;File FileName=&quot;Pkg_arm64_test.msix&quot; Size=&quot;999&quot; Digest=&quot;d2&quot;/&gt;</Xml></UpdateInfo>"
        "<UpdateInfo><Xml>&lt;UpdateIdentity UpdateID=&quot;u3&quot; RevisionNumber=&quot;3&quot;/&gt;"
        "&lt;File FileName=&quot;Pkg_x64_test.msix&quot; Size=&quot;888&quot; Digest=&quot;d3&quot;/&gt;</Xml></UpdateInfo>"
        "<UpdateInfo><Xml>&lt;UpdateIdentity UpdateID=&quot;u4&quot; RevisionNumber=&quot;4&quot;/&gt;"
        "&lt;File FileName=&quot;Pkg_x86_test.msix&quot; Size=&quot;777&quot; Digest=&quot;d4&quot;/&gt;</Xml></UpdateInfo>";

    auto x64_revs = parse_fe3_sync_revisions(sample_sync_resp, Arch::X64);
    assert(x64_revs.size() == 2 && x64_revs[0].update_id == "u1" && x64_revs[1].update_id == "u3");
    auto x86_revs = parse_fe3_sync_revisions(sample_sync_resp, Arch::X86);
    assert(x86_revs.size() == 2 && x86_revs[0].update_id == "u1" && x86_revs[1].update_id == "u4");
    auto arm64_revs = parse_fe3_sync_revisions(sample_sync_resp, Arch::Arm64);
    assert(arm64_revs.size() == 2 && arm64_revs[1].update_id == "u2");

    // Real two-section FE3 SyncUpdates Core + Extended fragment pairing
    std::string paired_sync_resp =
        "<NewUpdates><UpdateInfo><ID>42</ID><Xml>&lt;UpdateIdentity UpdateID=&quot;real-guid-1&quot; RevisionNumber=&quot;7&quot;/&gt;&lt;SecuredFragment/&gt;</Xml></UpdateInfo></NewUpdates>"
        "<ExtendedUpdateInfo><Updates><Update><ID>42</ID><Xml>&lt;ExtendedProperties PackageIdentityName=&quot;Microsoft.LanguageExperiencePackfr-CA&quot;/&gt;"
        "&lt;Files&gt;&lt;File FileName=&quot;Abm_block&quot; PatchingType=&quot;DynamicMetadata&quot;/&gt;"
        "&lt;File FileName=&quot;opaque.appx&quot; InstallerSpecificIdentifier=&quot;Microsoft.LanguageExperiencePackfr-CA_26100.5.0.0_neutral__8wekyb3d8bbwe&quot; Digest=&quot;b64sha&quot; Size=&quot;54321&quot;/&gt;&lt;/Files&gt;</Xml></Update></Updates></ExtendedUpdateInfo>";
    auto paired_revs = parse_fe3_sync_revisions(paired_sync_resp, Arch::X64);
    assert(paired_revs.size() == 1 && paired_revs[0].update_id == "real-guid-1" && paired_revs[0].revision_number == "7");
    assert(paired_revs[0].file_name == "Microsoft.LanguageExperiencePackfr-CA_26100.5.0.0_neutral__8wekyb3d8bbwe.appx");

    std::string sample_ext_resp =
        "<FileLocation><Url>http://tlu.dl.delivery.mp.microsoft.com/filestreamingservice/files/abc.appx?P1=1799001234&amp;P2=404&amp;P4=sig</Url>"
        "<FileDigest>hash123</FileDigest></FileLocation>";
    auto urls = parse_fe3_download_urls(sample_ext_resp);
    assert(urls.size() == 1 && urls[0].file_name == "abc.appx" && urls[0].expires_unix == 1799001234ULL);

    // 3. intl.cpl Atomic XML Generator (Win8-11)
    SyncOptions opts;
    opts.target_bcp47 = "fr-CA";
    opts.fallback_bcp47 = "en-US";
    opts.copy_to_welcome_screen = true;
    opts.copy_to_new_users = true;
    opts.set_system_locale = true;
    opts.add_keyboard = true;
    std::string intl_xml = build_intl_unattend_xml(opts, fr->keyboard_id);
    assert(intl_xml.find("urn:longhornGlobalizationUnattend") != std::string::npos);
    assert(intl_xml.find("CopySettingsToSystemAcct=\"true\"") != std::string::npos);
    assert(intl_xml.find("<gs:SystemLocale Name=\"fr-CA\" />") != std::string::npos);

    // 4. Office VersionDescriptor.xml, inline CDN deltas & zero-ODT ClickToRun cmdline
    auto vd_build = parse_office_version_descriptor("<Version><Available Build=\"16.0.18324.20194\" /></Version>");
    assert(vd_build.has_value() && *vd_build == "16.0.18324.20194");

    OfficeC2RInfo off;
    off.installed = true;
    off.platform = "x64";
    off.version = "16.0.18324.20194";
    off.cdn_base_url = "http://officecdn.microsoft.com/pr/492350f6-3a01-4f97-b9c0-c7c6ddf67d60";

    auto deltas = build_office_language_delta_files(off, "fr-fr", 1036, false);
    assert(deltas.size() == 6 && deltas[0].file_name == "v64_16.0.18324.20194.cab" && deltas[3].file_name == "i641036.cab");

    std::string c2r_full = build_office_c2r_add_cmdline(off, "C:\\Cache", "fr-fr", false, false);
    assert(c2r_full.find("productstoadd=LanguagePack.16_fr-fr_x-none") != std::string::npos);
    std::string c2r_proof = build_office_c2r_add_cmdline(off, "C:\\Cache", "de-de", true, false);
    assert(c2r_proof.find("productstoadd=ProofingTools.16_de-de_x-none") != std::string::npos);
    std::string c2r_rm = build_office_c2r_remove_cmdline("O365ProPlusRetail", "fr-fr", false);
    assert(c2r_rm.find("productstoremove=O365ProPlusRetail.16_fr-fr_x-none") != std::string::npos);

    // 5. lpksetup.exe compatibility CLI parser
    auto lpk1 = parse_lpksetup_args({"C:\\Windows\\System32\\lpksetup.exe", "/i", "fr-CA", "de-DE", "/p", "C:\\cabs\\lp.cab", "/s", "/r"});
    assert(lpk1.install && !lpk1.uninstall && lpk1.silent && lpk1.no_reboot);
    assert(lpk1.cab_path == "C:\\cabs\\lp.cab" && lpk1.langs.size() == 2);

    // 6. LangSwitch v2 advanced features: UWP split-pack filter, Offline OOBE unattend, Profiles, Legacy MSI, UI i18n
    assert(get_inbox_uwp_apps().size() >= 6);
    std::vector<Fe3DownloadFile> uwp_files = {
        {"http://x/Notepad_x64.msix", "Microsoft.WindowsNotepad_x64.msix", "", 0},
        {"http://x/Notepad_fr.appx", "Microsoft.WindowsNotepad_split.language-fr_1.0.appx", "", 0},
        {"http://x/Notepad_fr.BlockMap", "Microsoft.WindowsNotepad_split.language-fr_1.0.BlockMap", "", 0},
        {"http://x/Notepad_de.appx", "Microsoft.WindowsNotepad_split.language-de_1.0.appx", "", 0}
    };
    auto fr_splits = filter_uwp_language_split_files(uwp_files, "fr-CA");
    assert(fr_splits.size() == 1 && fr_splits[0].file_name.find("language-fr") != std::string::npos);

    std::string oobe = build_offline_oobe_unattend_xml("ja-JP", "0411:00000411", Arch::Arm64);
    assert(oobe.find("processorArchitecture=\"arm64\"") != std::string::npos);
    assert(oobe.find("<UILanguage>ja-JP</UILanguage>") != std::string::npos);

    LanguageProfile prof{"Work Bilingual", "en-US", "en-US", "fr-fr", {"en-us", "fr-fr", "es-es"}, "0c0c:00001009", false};
    std::string prof_json = serialize_language_profile(prof);
    auto prof_rt = parse_language_profile(prof_json);
    assert(prof_rt.has_value() && prof_rt->name == "Work Bilingual" && !prof_rt->office_follow_windows);
    assert(prof_rt->office_proofing.size() == 3 && prof_rt->office_proofing[1] == "fr-fr");

    assert(find_legacy_office_msi_proofing_url("fr-fr", Arch::X64).has_value());
    assert(find_legacy_office_msi_proofing_url("fr-fr", Arch::X86).has_value());

    i18n::set_ui_language("fr-CA");
    assert(i18n::tr("tab.windows") == "Langues Windows");
    i18n::load_translations_from_ini_text("# comment\ntab.windows=Custom FR\n");
    assert(i18n::tr("tab.windows") == "Custom FR");
    i18n::set_ui_language("en-US");
    assert(i18n::tr("tab.windows") == "Windows Languages");

    // 7. v0.3.0: Expanded 44-language catalog & verified .langkit SHA-256 manifest serialization
    assert(get_language_catalog().size() >= 40);
    auto sk = find_language_by_tag("sk-SK");
    assert(sk.has_value() && sk->lcid == 1051);
    auto id_lang = find_language_by_tag("id-ID");
    assert(id_lang.has_value() && id_lang->office_culture == "id-id");

    std::vector<LangkitFileEntry> kit_files = {
        {"LXP/fr-CA/pack.appx", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        {"CBS/fr-CA/lp.cab", "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"}
    };
    std::string kit_json = serialize_langkit_manifest("10.0.26100.1", "x64", "16.0.18324.20194", kit_files);
    assert(kit_json.find("\"format\": \"langkit-v2\"") != std::string::npos);
    auto parsed_kit = parse_langkit_manifest_files(kit_json);
    assert(parsed_kit.size() == 2);
    assert(parsed_kit[0].rel_path == "LXP/fr-CA/pack.appx");
    assert(parsed_kit[0].sha256_hex == kit_files[0].sha256_hex);
    assert(parsed_kit[1].rel_path == "CBS/fr-CA/lp.cab");
    assert(parsed_kit[1].sha256_hex == kit_files[1].sha256_hex);

    // 8. v0.4.0: Tier-3 .ini String Overlay parser/serializer & Win32 RT_STRING UTF-16 block codec
    assert(normalize_overlay_module_name("C:\\Windows\\System32\\en-US\\Notepad.exe.mui") == "notepad.exe");
    const std::string sample_ini =
        "\xEF\xBB\xBF; comment\n"
        "[meta]\nlang=fr-CA\nfallback=en-US\n\n"
        "[notepad.exe.strings]\n1=Sans titre\n5=Bloc-notes\\nLigne 2\n\n"
        "[global.text]\n&File=&Fichier\nCancel=Annuler\n";
    auto ov = parse_string_overlay_ini(sample_ini);
    assert(ov.lang == "fr-CA" && ov.fallback == "en-US");
    auto id1 = lookup_overlay_string_by_id(ov, "C:\\Windows\\System32\\en-US\\notepad.exe.mui", 1);
    assert(id1.has_value() && *id1 == "Sans titre");
    auto id5 = lookup_overlay_string_by_id(ov, "notepad.exe", 5);
    assert(id5.has_value() && *id5 == "Bloc-notes\nLigne 2");
    auto txt = lookup_overlay_text(ov, "anything.exe", "&File");
    assert(txt.has_value() && *txt == "&Fichier");

    auto ov_rt = parse_string_overlay_ini(serialize_string_overlay_ini(ov));
    assert(lookup_overlay_string_by_id(ov_rt, "notepad.exe", 5) == id5);
    assert(lookup_overlay_text(ov_rt, "x.exe", "Cancel") == std::optional<std::string>("Annuler"));

    std::array<std::u16string, 16> blk{};
    blk[0] = utf8_to_u16("Français — 日本語");
    blk[7] = utf8_to_u16("Enregistrer &sous...");
    auto raw_blk = encode_rt_string_block(blk);
    std::array<std::u16string, 16> blk_rt{};
    assert(decode_rt_string_block(raw_blk, blk_rt));
    assert(u16_to_utf8(blk_rt[0]) == "Français — 日本語");
    assert(u16_to_utf8(blk_rt[7]) == "Enregistrer &sous...");
    assert(blk_rt[15].empty());

    // 9. v0.4.1: Single best OS-matched LXP build selector (prevents downloading all ~18 historical builds)
    uint32_t vq[4]{};
    bool vq_ok = parse_package_version_quad("Microsoft.LanguageExperiencePackfr-CA_26100.42.155.0_neutral__8wekyb3d8bbwe.appx", vq);
    assert(vq_ok);
    assert(vq[0] == 26100 && vq[1] == 42 && vq[2] == 155 && vq[3] == 0);
    (void)vq_ok;
    (void)vq;
    std::vector<Fe3DownloadFile> fe3_hist = {
        {"https://cdn/17763", "Microsoft.LanguageExperiencePackfr-CA_17763.19.72.0_neutral__8wekyb3d8bbwe.appx", "", 0},
        {"https://cdn/19041", "Microsoft.LanguageExperiencePackfr-CA_19041.68.210.0_neutral__8wekyb3d8bbwe.appx", "", 0},
        {"https://cdn/22621", "Microsoft.LanguageExperiencePackfr-CA_22621.45.217.0_neutral__8wekyb3d8bbwe.appx", "", 0},
        {"https://cdn/26058", "Microsoft.LanguageExperiencePackfr-CA_26058.1.1.0_neutral__8wekyb3d8bbwe.appx", "", 0},
        {"https://cdn/26100_old", "Microsoft.LanguageExperiencePackfr-CA_26100.12.50.0_neutral__8wekyb3d8bbwe.appx", "", 0},
        {"https://cdn/26100_new", "Microsoft.LanguageExperiencePackfr-CA_26100.42.155.0_neutral__8wekyb3d8bbwe.appx", "", 0},
        {"https://cdn/26100_enc", "Microsoft.LanguageExperiencePackfr-CA_26100.99.999.0_neutral__8wekyb3d8bbwe.eappx", "", 0},
        {"https://cdn/blockmap", "Microsoft.LanguageExperiencePackfr-CA_26100.42.155.0_neutral__8wekyb3d8bbwe.BlockMap", "", 0}
    };
    auto pick_26100 = select_best_lxp_download(fe3_hist, 26100);
    assert(pick_26100.has_value() && pick_26100->url == "https://cdn/26100_new");
    auto pick_22631 = select_best_lxp_download(fe3_hist, 22631);
    assert(pick_22631.has_value() && pick_22631->url == "https://cdn/22621");
    auto pick_19045 = select_best_lxp_download(fe3_hist, 19045);
    assert(pick_19045.has_value() && pick_19045->url == "https://cdn/19041");

    std::cout << "All LangSwitch v0.4.1 portable parser, catalog, .langkit, overlay, RT_STRING, LXP selector & i18n tests passed!\n";
    return 0;
}
