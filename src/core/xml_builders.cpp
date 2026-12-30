#include "langswitch/xml_builders.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace ls {

namespace {

std::string to_lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string xml_unescape_basic(std::string s) {
    auto replace_all = [&](const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replace_all("&amp;", "&");
    replace_all("&lt;", "<");
    replace_all("&gt;", ">");
    replace_all("&quot;", "\"");
    replace_all("&apos;", "'");
    return s;
}

std::optional<std::string> extract_tag_content(const std::string& xml,
                                               const std::string& tag,
                                               size_t start_pos = 0,
                                               size_t* end_pos_out = nullptr) {
    const std::string open_prefix = "<" + tag;
    size_t open = xml.find(open_prefix, start_pos);
    while (open != std::string::npos) {
        size_t after = open + open_prefix.size();
        if (after < xml.size() && (xml[after] == '>' || xml[after] == ' ' || xml[after] == '\t' || xml[after] == '\r' || xml[after] == '\n')) {
            break;
        }
        open = xml.find(open_prefix, after);
    }
    if (open == std::string::npos) return std::nullopt;
    size_t gt = xml.find('>', open);
    if (gt == std::string::npos) return std::nullopt;
    if (gt > 0 && xml[gt - 1] == '/') {
        if (end_pos_out) *end_pos_out = gt + 1;
        return std::string();
    }
    const std::string close_tag = "</" + tag + ">";
    size_t close = xml.find(close_tag, gt + 1);
    if (close == std::string::npos) return std::nullopt;
    if (end_pos_out) *end_pos_out = close + close_tag.size();
    return xml.substr(gt + 1, close - (gt + 1));
}

std::optional<std::string> extract_attr(const std::string& tag_text, const std::string& attr_name) {
    const std::string pat = attr_name + "=\"";
    size_t pos = tag_text.find(pat);
    if (pos == std::string::npos) return std::nullopt;
    pos += pat.size();
    size_t end = tag_text.find('"', pos);
    if (end == std::string::npos) return std::nullopt;
    return xml_unescape_basic(tag_text.substr(pos, end - pos));
}

bool package_matches_arch(const std::string& filename_or_moniker, Arch filter_arch) {
    if (filter_arch == Arch::Unknown) return true;
    const std::string lower = to_lower_copy(filename_or_moniker);
    // Neutral packages apply to every architecture (many LXPs are neutral!)
    if (lower.find("_neutral_") != std::string::npos || lower.find(".neutral.") != std::string::npos) {
        return true;
    }
    // Check arm64 BEFORE arm so arm64 isn't misclassified as 32-bit arm
    const bool is_arm64 = lower.find("_arm64_") != std::string::npos || lower.find("arm64") != std::string::npos;
    const bool is_x64 = lower.find("_x64_") != std::string::npos || lower.find("amd64") != std::string::npos;
    const bool is_x86 = lower.find("_x86_") != std::string::npos;

    if (!is_arm64 && !is_x64 && !is_x86) return true; // Architecture-agnostic filename
    switch (filter_arch) {
        case Arch::Arm64: return is_arm64;
        case Arch::X64:   return is_x64;
        case Arch::X86:   return is_x86;
        default:          return true;
    }
}

} // namespace

std::string xml_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default:   out += c;        break;
        }
    }
    return out;
}

std::string build_fe3_get_cookie_soap(const std::string& created_iso,
                                      const std::string& expires_iso) {
    (void)expires_iso;
    std::ostringstream os;
    os << R"(<?xml version="1.0" encoding="utf-8"?>)"
       << R"(<Envelope xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns="http://www.w3.org/2003/05/soap-envelope">)"
       << R"(<Header>)"
       << R"(<Action d3p1:mustUnderstand="1" xmlns:d3p1="http://www.w3.org/2003/05/soap-envelope" xmlns="http://www.w3.org/2005/08/addressing">http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService/GetCookie</Action>)"
       << R"(<MessageID xmlns="http://www.w3.org/2005/08/addressing">urn:uuid:6c9d2e41-2a31-4f9b-9c3c-7c52a1b44001</MessageID>)"
       << R"(<To d3p1:mustUnderstand="1" xmlns:d3p1="http://www.w3.org/2003/05/soap-envelope" xmlns="http://www.w3.org/2005/08/addressing">https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx</To>)"
       << R"(<Security d3p1:mustUnderstand="1" xmlns:d3p1="http://www.w3.org/2003/05/soap-envelope" xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd">)"
       << R"(<Timestamp xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">)"
       << "<Created>" << xml_escape(created_iso) << "</Created>"
       << R"(<Expires>2044-08-02T20:09:03Z</Expires>)"
       << R"(</Timestamp>)"
       << R"(<WindowsUpdateTicketsToken d4p1:id="ClientMSA" xmlns:d4p1="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd" xmlns="http://schemas.microsoft.com/msus/2014/10/WindowsUpdateAuthorization"></WindowsUpdateTicketsToken>)"
       << R"(</Security></Header>)"
       << R"(<Body><GetCookie xmlns="http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService">)"
       << R"(<oldCookie><Expiration>2016-07-27T07:18:09Z</Expiration></oldCookie>)"
       << R"(<lastChange>2015-10-21T17:01:07.1472913Z</lastChange>)"
       << "<currentTime>" << xml_escape(created_iso) << "</currentTime>"
       << R"(<protocolVersion>2.50</protocolVersion></GetCookie></Body></Envelope>)";
    return os.str();
}

std::string build_fe3_sync_updates_soap(const std::string& encrypted_cookie,
                                        const std::string& wu_category_id,
                                        const std::string& created_iso,
                                        const std::string& expires_iso,
                                        uint32_t os_build,
                                        Arch arch) {
    // Full baseline non-leaf infrastructure category IDs expected by Microsoft FE3
    static const int kBaselineIds[] = {
        1, 2, 3, 10, 11, 17, 19, 2359974, 2359977, 5143990, 5169043, 5169044, 5169047,
        8788830, 8806526, 9125350, 9154769, 10809856, 23110993, 23110994, 23110995,
        23110996, 23110999, 23111000, 23111001, 23111002, 23111003, 23111004, 24513870,
        28880263, 30077688, 30486944, 59830006, 59830007, 59830008, 60484010, 62450018,
        62450019, 62450020, 98959022, 98959023, 98959024, 98959025, 98959026, 105939029,
        105995585, 106017178, 107825194, 117765322, 129905029, 130040030, 130040031,
        130040032, 130040033, 133399034, 138372035, 138372036, 139536037, 139536038,
        139536039, 139536040, 142045136, 158941041, 158941042, 158941043, 158941044,
        159776047, 160733048, 160733049, 160733050, 160733051, 160733055, 160733056,
        161870057, 161870058, 161870059
    };

    const std::string os_ver = "10.0." + std::to_string(os_build ? os_build : 26100) + ".0";
    const std::string arch_str = (arch == Arch::Arm64) ? "ARM64" : (arch == Arch::X86 ? "x86" : "AMD64");
    const std::string device_attrs =
        "BranchReadinessLevel=CB;CurrentBranch=;OEMModel=Virtual Machine;FlightRing=Retail;AttrDataVer=21;"
        "SystemManufacturer=Microsoft Corporation;InstallLanguage=en-US;OSUILocale=en-US;InstallationType=Client;"
        "FlightingBranchName=;FirmwareVersion=Hyper-V UEFI Release v2.5;SystemProductName=Virtual Machine;"
        "OSSkuId=48;FlightContent=Mainline;App=WU_STORE;OEMName_Uncleaned=Microsoft Corporation;AppVer=0.0.0.0;"
        "OSArchitecture=" + arch_str + ";SystemSKU=None;UpdateManagementGroup=2;IsFlightingEnabled=0;"
        "IsDeviceRetailDemo=0;TelemetryLevel=3;OSVersion=" + os_ver + ";DeviceFamily=Windows.Desktop;";

    std::ostringstream os;
    os << R"(<?xml version="1.0" encoding="utf-8"?>)"
       << R"(<s:Envelope xmlns:a="http://www.w3.org/2005/08/addressing" xmlns:s="http://www.w3.org/2003/05/soap-envelope">)"
       << R"(<s:Header>)"
       << R"(<a:Action s:mustUnderstand="1">http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService/SyncUpdates</a:Action>)"
       << R"(<a:MessageID>urn:uuid:6c9d2e41-2a31-4f9b-9c3c-7c52a1b44002</a:MessageID>)"
       << R"(<a:To s:mustUnderstand="1">https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx</a:To>)"
       << R"(<o:Security s:mustUnderstand="1" xmlns:o="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd">)"
       << R"(<Timestamp xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">)"
       << "<Created>" << xml_escape(created_iso) << "</Created>"
       << R"(<Expires>2044-08-02T20:09:03Z</Expires>)"
       << R"(</Timestamp>)"
       << R"(<wuws:WindowsUpdateTicketsToken wsu:id="ClientMSA" xmlns:wsu="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd" xmlns:wuws="http://schemas.microsoft.com/msus/2014/10/WindowsUpdateAuthorization"></wuws:WindowsUpdateTicketsToken>)"
       << R"(</o:Security></s:Header>)"
       << R"(<s:Body><SyncUpdates xmlns="http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService">)"
       << "<cookie><Expiration>" << xml_escape(expires_iso) << "</Expiration><EncryptedData>"
       << xml_escape(encrypted_cookie) << "</EncryptedData></cookie>"
       << "<parameters><ExpressQuery>false</ExpressQuery><InstalledNonLeafUpdateIDs>";
    for (int id : kBaselineIds) {
        os << "<int>" << id << "</int>";
    }
    os << "</InstalledNonLeafUpdateIDs><OtherCachedUpdateIDs/><SkipSoftwareSync>false</SkipSoftwareSync>"
       << "<NeedTwoGroupOutOfScopeUpdates>true</NeedTwoGroupOutOfScopeUpdates>"
       << "<FilterAppCategoryIds><CategoryIdentifier><Id>" << xml_escape(wu_category_id)
       << "</Id></CategoryIdentifier></FilterAppCategoryIds>"
       << "<TreatAppCategoryIdsAsInstalled>true</TreatAppCategoryIdsAsInstalled>"
       << "<AlsoPerformRegularSync>false</AlsoPerformRegularSync><ComputerSpec/>"
       << "<ExtendedUpdateInfoParameters><XmlUpdateFragmentTypes>"
       << "<XmlUpdateFragmentType>Extended</XmlUpdateFragmentType>"
       << "<XmlUpdateFragmentType>Published</XmlUpdateFragmentType>"
       << "<XmlUpdateFragmentType>Core</XmlUpdateFragmentType>"
       << "</XmlUpdateFragmentTypes><Locales><string>en-US</string><string>en</string></Locales></ExtendedUpdateInfoParameters>"
       << "<ClientPreferredLanguages><string>en-US</string></ClientPreferredLanguages>"
       << "<ProductsParameters><SyncCurrentVersionOnly>false</SyncCurrentVersionOnly>"
       << "<DeviceAttributes>" << device_attrs << "</DeviceAttributes>"
       << "<CallerAttributes>Interactive=1;IsSeeker=0;</CallerAttributes>"
       << "<Products/></ProductsParameters></parameters></SyncUpdates></s:Body></s:Envelope>";
    return os.str();
}

std::string build_fe3_extended_info_soap(const std::string& encrypted_cookie,
                                         const std::vector<Fe3UpdateRevision>& revisions,
                                         const std::string& created_iso,
                                         const std::string& expires_iso) {
    const std::string device_attrs =
        "BranchReadinessLevel=CB;CurrentBranch=;OEMModel=Virtual Machine;FlightRing=Retail;AttrDataVer=21;"
        "SystemManufacturer=Microsoft Corporation;InstallLanguage=en-US;OSUILocale=en-US;InstallationType=Client;"
        "FlightingBranchName=;FirmwareVersion=Hyper-V UEFI Release v2.5;SystemProductName=Virtual Machine;"
        "OSSkuId=48;FlightContent=Mainline;App=WU_STORE;OEMName_Uncleaned=Microsoft Corporation;AppVer=0.0.0.0;"
        "OSArchitecture=AMD64;SystemSKU=None;UpdateManagementGroup=2;IsFlightingEnabled=0;"
        "IsDeviceRetailDemo=0;TelemetryLevel=3;OSVersion=10.0.22621.1;DeviceFamily=Windows.Desktop;";

    std::ostringstream os;
    os << R"(<?xml version="1.0" encoding="utf-8"?>)"
       << R"(<s:Envelope xmlns:a="http://www.w3.org/2005/08/addressing" xmlns:s="http://www.w3.org/2003/05/soap-envelope">)"
       << R"(<s:Header>)"
       << R"(<a:Action s:mustUnderstand="1">http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService/GetExtendedUpdateInfo2</a:Action>)"
       << R"(<a:MessageID>urn:uuid:6c9d2e41-2a31-4f9b-9c3c-7c52a1b44003</a:MessageID>)"
       << R"(<a:To s:mustUnderstand="1">https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx/secured</a:To>)"
       << R"(<o:Security s:mustUnderstand="1" xmlns:o="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd">)"
       << R"(<Timestamp xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">)"
       << "<Created>" << xml_escape(created_iso) << "</Created>"
       << R"(<Expires>2044-08-02T20:09:03Z</Expires>)"
       << R"(</Timestamp>)"
       << R"(<wuws:WindowsUpdateTicketsToken wsu:id="ClientMSA" xmlns:wsu="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd" xmlns:wuws="http://schemas.microsoft.com/msus/2014/10/WindowsUpdateAuthorization"></wuws:WindowsUpdateTicketsToken>)"
       << R"(</o:Security></s:Header>)"
       << R"(<s:Body><GetExtendedUpdateInfo2 xmlns="http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService">)"
       << "<cookie><Expiration>" << xml_escape(expires_iso) << "</Expiration><EncryptedData>"
       << xml_escape(encrypted_cookie) << "</EncryptedData></cookie><updateIDs>";
    for (const auto& rev : revisions) {
        os << "<UpdateIdentity><UpdateID>" << xml_escape(rev.update_id)
           << "</UpdateID><RevisionNumber>" << xml_escape(rev.revision_number)
           << "</RevisionNumber></UpdateIdentity>";
    }
    os << "</updateIDs><infoTypes><XmlUpdateFragmentType>FileUrl</XmlUpdateFragmentType>"
       << "<XmlUpdateFragmentType>FileDecryption</XmlUpdateFragmentType></infoTypes>"
       << "<deviceAttributes>" << device_attrs << "</deviceAttributes>"
       << "</GetExtendedUpdateInfo2></s:Body></s:Envelope>";
    return os.str();
}

std::string build_displaycatalog_pfn_url(const std::string& package_family_name) {
    return "https://displaycatalog.mp.microsoft.com/v7.0/products/lookup?value=" +
           package_family_name +
           "&market=US&languages=en-US,en&alternateId=PackageFamilyName&fieldsTemplate=Details";
}

std::string build_fe3_cbs_lp_sync_soap(const std::string& encrypted_cookie,
                                       const std::string& created_iso,
                                       const std::string& expires_iso,
                                       uint32_t os_build,
                                       Arch arch,
                                       const std::string& bcp47) {
    const std::string os_ver = "10.0." + std::to_string(os_build ? os_build : 26100) + ".0";
    const std::string arch_str = (arch == Arch::Arm64) ? "ARM64" : (arch == Arch::X86 ? "x86" : "x64");
    const std::string device_attrs =
        "E:BranchReadinessLevel=CBB&amp;ProcessorIdentifier=" + arch_str +
        "&amp;FlightRing=Retail&amp;InstallLanguage=" + xml_escape(bcp47) +
        "&amp;InstallationType=Client&amp;OSSkuId=48&amp;OSVersion=" + os_ver +
        "&amp;DeviceFamily=Windows.Desktop";

    std::ostringstream os;
    os << R"(<?xml version="1.0" encoding="utf-8"?>)"
       << R"(<s:Envelope xmlns:a="http://www.w3.org/2005/08/addressing" xmlns:s="http://www.w3.org/2003/05/soap-envelope">)"
       << R"(<s:Header>)"
       << R"(<a:Action s:mustUnderstand="1">http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService/SyncUpdates</a:Action>)"
       << R"(<a:MessageID>urn:uuid:6c9d2e41-2a31-4f9b-9c3c-7c52a1b44010</a:MessageID>)"
       << R"(<a:To s:mustUnderstand="1">https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx</a:To>)"
       << R"(<o:Security s:mustUnderstand="1" xmlns:o="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd">)"
       << R"(<u:Timestamp xmlns:u="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">)"
       << "<u:Created>" << xml_escape(created_iso) << "</u:Created>"
       << "<u:Expires>" << xml_escape(expires_iso) << "</u:Expires>"
       << R"(</u:Timestamp></o:Security></s:Header>)"
       << R"(<s:Body><SyncUpdates xmlns="http://www.microsoft.com/SoftwareDistribution/Server/ClientWebService">)"
       << "<cookie><Expiration>" << xml_escape(expires_iso) << "</Expiration><EncryptedData>"
       << xml_escape(encrypted_cookie) << "</EncryptedData></cookie>"
       << "<parameters><ExpressQuery>false</ExpressQuery><InstalledNonLeafUpdateIDs/>"
       << "<OtherCachedUpdateIDs/><SkipSoftwareSync>false</SkipSoftwareSync>"
       << "<NeedTwoGroupOutOfScopeUpdates>true</NeedTwoGroupOutOfScopeUpdates>"
       << "<AlsoPerformRegularSync>true</AlsoPerformRegularSync><ComputerSpec/>"
       << "<ExtendedUpdateInfoParameters><XmlUpdateFragmentTypes>"
       << "<XmlUpdateFragmentType>Extended</XmlUpdateFragmentType>"
       << "<XmlUpdateFragmentType>LocalizedProperties</XmlUpdateFragmentType>"
       << "</XmlUpdateFragmentTypes><Locales><string>" << xml_escape(bcp47) << "</string></Locales></ExtendedUpdateInfoParameters>"
       << "<ClientPreferredLanguages><string>" << xml_escape(bcp47) << "</string></ClientPreferredLanguages>"
       << "<ProductsParameters><SyncCurrentVersionOnly>true</SyncCurrentVersionOnly>"
       << "<DeviceAttributes>" << device_attrs << "</DeviceAttributes>"
       << "<CallerAttributes>Interactive=1;IsSeeker=1;Acquisition=1;</CallerAttributes>"
       << "<Products>PN=Client.OS.rs2." << arch_str << "&amp;V=" << os_ver << "</Products>"
       << "</ProductsParameters></parameters></SyncUpdates></s:Body></s:Envelope>";
    return os.str();
}

std::optional<std::string> parse_fe3_cookie(const std::string& soap_xml) {
    auto cookie = extract_tag_content(soap_xml, "EncryptedData");
    if (!cookie || cookie->empty()) return std::nullopt;
    return xml_unescape_basic(*cookie);
}

std::vector<Fe3UpdateRevision> parse_fe3_sync_revisions(const std::string& soap_xml, Arch filter_arch) {
    std::vector<Fe3UpdateRevision> results;

    // Path 1: Real FE3 response pairs <NewUpdates>/<UpdateInfo> (Core: UpdateIdentity + SecuredFragment)
    // with <ExtendedUpdateInfo>/<Updates>/<Update> (Extended: Files + InstallerSpecificIdentifier) by <ID>.
    auto new_updates = extract_tag_content(soap_xml, "NewUpdates");
    auto ext_info = extract_tag_content(soap_xml, "ExtendedUpdateInfo");
    if (new_updates && ext_info) {
        std::vector<std::pair<std::string, std::string>> core_by_id;
        size_t pos = 0;
        while (true) {
            size_t next_pos = 0;
            auto blk = extract_tag_content(*new_updates, "UpdateInfo", pos, &next_pos);
            if (!blk) break;
            pos = next_pos;
            auto id = extract_tag_content(*blk, "ID");
            auto xml = extract_tag_content(*blk, "Xml");
            if (id && xml) core_by_id.push_back({*id, xml_unescape_basic(*xml)});
        }

        auto ext_updates = extract_tag_content(*ext_info, "Updates");
        if (ext_updates) {
            size_t epos = 0;
            while (true) {
                size_t next_pos = 0;
                auto ublk = extract_tag_content(*ext_updates, "Update", epos, &next_pos);
                if (!ublk) break;
                epos = next_pos;
                auto id = extract_tag_content(*ublk, "ID");
                auto exml_raw = extract_tag_content(*ublk, "Xml");
                if (!id || !exml_raw) continue;
                std::string exml = xml_unescape_basic(*exml_raw);
                if (exml.find("<Files") == std::string::npos) continue;

                // Find matching Core fragment by numeric ID
                const std::string* cxml = nullptr;
                for (const auto& [cid, cbody] : core_by_id) {
                    if (cid == *id) { cxml = &cbody; break; }
                }
                if (!cxml || cxml->find("SecuredFragment") == std::string::npos) continue;

                size_t id_tag = cxml->find("<UpdateIdentity");
                if (id_tag == std::string::npos) continue;
                size_t id_end = cxml->find('>', id_tag);
                if (id_end == std::string::npos) continue;
                std::string id_elem = cxml->substr(id_tag, id_end - id_tag + 1);
                auto uid = extract_attr(id_elem, "UpdateID");
                auto rev = extract_attr(id_elem, "RevisionNumber");
                if (!uid || !rev) continue;

                std::string pkg_id;
                if (auto pi = extract_attr(exml, "PackageIdentityName")) pkg_id = *pi;

                // Find the main installable <File ...> (skip BlockMap / DynamicMetadata / .cab)
                std::string best_fname, best_ident, best_digest;
                uint64_t best_size = 0;
                size_t fpos = 0;
                while ((fpos = exml.find("<File ", fpos)) != std::string::npos) {
                    size_t fend = exml.find('>', fpos);
                    if (fend == std::string::npos) break;
                    std::string ftag = exml.substr(fpos, fend - fpos + 1);
                    fpos = fend + 1;

                    auto patch_type = extract_attr(ftag, "PatchingType");
                    if (patch_type && *patch_type == "DynamicMetadata") continue;
                    auto fn = extract_attr(ftag, "FileName");
                    if (!fn || fn->empty()) continue;
                    std::string fn_low = to_lower_copy(*fn);
                    if (fn_low.ends_with(".cab") || fn_low.starts_with("abm_")) continue;

                    auto ident = extract_attr(ftag, "InstallerSpecificIdentifier");
                    std::string ext;
                    size_t dot = fn->rfind('.');
                    if (dot != std::string::npos) ext = fn->substr(dot);
                    best_ident = ident ? *ident : pkg_id;
                    best_fname = (!best_ident.empty() && !ext.empty()) ? (best_ident + ext) : *fn;
                    if (auto dg = extract_attr(ftag, "Digest")) best_digest = *dg;
                    if (auto sz = extract_attr(ftag, "Size")) {
                        try { best_size = std::stoull(*sz); } catch (...) {}
                    }
                    break;
                }

                if (best_fname.empty()) continue;
                const std::string match_key = !best_ident.empty() ? best_ident : best_fname;
                if (!package_matches_arch(match_key, filter_arch)) continue;

                Fe3UpdateRevision item;
                item.update_id = *uid;
                item.revision_number = *rev;
                item.package_moniker = !best_ident.empty() ? best_ident : pkg_id;
                item.file_name = best_fname;
                item.sha256_b64 = best_digest;
                item.size_bytes = best_size;
                results.push_back(std::move(item));
            }
        }
        if (!results.empty()) return results;
    }

    // Path 2: Single-block <UpdateInfo> format (used by CBS/legacy responses & compact unit tests)
    const std::string unescaped = xml_unescape_basic(soap_xml);

    size_t pos = 0;
    while (true) {
        size_t next_pos = 0;
        auto block = extract_tag_content(unescaped, "UpdateInfo", pos, &next_pos);
        if (!block) break;
        pos = next_pos;

        // Look for <UpdateIdentity UpdateID="..." RevisionNumber="..."/>
        size_t id_tag = block->find("<UpdateIdentity");
        if (id_tag == std::string::npos) continue;
        size_t id_end = block->find('>', id_tag);
        if (id_end == std::string::npos) continue;
        std::string id_elem = block->substr(id_tag, id_end - id_tag + 1);
        auto uid = extract_attr(id_elem, "UpdateID");
        auto rev = extract_attr(id_elem, "RevisionNumber");
        if (!uid || !rev) continue;

        std::string moniker;
        if (auto m = extract_attr(*block, "PackageMoniker")) {
            moniker = *m;
        }
        std::string fname;
        std::string sha256;
        uint64_t size_bytes = 0;

        size_t file_pos = block->find("<File ");
        if (file_pos != std::string::npos) {
            size_t file_end = block->find('>', file_pos);
            if (file_end != std::string::npos) {
                std::string ftag = block->substr(file_pos, file_end - file_pos + 1);
                if (auto fn = extract_attr(ftag, "FileName")) fname = *fn;
                if (auto dg = extract_attr(ftag, "Digest")) sha256 = *dg;
                if (auto sz = extract_attr(ftag, "Size")) {
                    try { size_bytes = std::stoull(*sz); } catch (...) {}
                }
            }
        }

        const std::string match_key = !fname.empty() ? fname : moniker;
        if (!match_key.empty() && !package_matches_arch(match_key, filter_arch)) {
            continue;
        }

        Fe3UpdateRevision item;
        item.update_id = *uid;
        item.revision_number = *rev;
        item.package_moniker = moniker;
        item.file_name = fname;
        item.sha256_b64 = sha256;
        item.size_bytes = size_bytes;
        results.push_back(std::move(item));
    }
    return results;
}

uint64_t parse_cdn_url_expiry(const std::string& url) {
    // Microsoft signed FE3 URLs contain query param P1=<unix_timestamp>
    size_t pos = url.find("P1=");
    if (pos == std::string::npos) pos = url.find("p1=");
    if (pos == std::string::npos) return 0;
    pos += 3;
    size_t end = pos;
    while (end < url.size() && std::isdigit(static_cast<unsigned char>(url[end]))) {
        ++end;
    }
    if (end == pos) return 0;
    try {
        return std::stoull(url.substr(pos, end - pos));
    } catch (...) {
        return 0;
    }
}

std::vector<Fe3DownloadFile> parse_fe3_download_urls(const std::string& soap_xml) {
    std::vector<Fe3DownloadFile> files;
    size_t pos = 0;
    while (true) {
        size_t next_pos = 0;
        auto loc = extract_tag_content(soap_xml, "FileLocation", pos, &next_pos);
        if (!loc) break;
        pos = next_pos;

        auto url = extract_tag_content(*loc, "Url");
        auto digest = extract_tag_content(*loc, "FileDigest");
        if (!url || url->empty()) continue;

        Fe3DownloadFile f;
        f.url = xml_unescape_basic(*url);
        if (digest) f.digest_b64 = xml_unescape_basic(*digest);
        f.expires_unix = parse_cdn_url_expiry(f.url);
        // Derive filename from URL path before '?'
        size_t q = f.url.find('?');
        std::string path_only = (q == std::string::npos) ? f.url : f.url.substr(0, q);
        size_t slash = path_only.rfind('/');
        f.file_name = (slash == std::string::npos) ? path_only : path_only.substr(slash + 1);
        files.push_back(std::move(f));
    }
    return files;
}

bool parse_package_version_quad(const std::string& filename, uint32_t out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    // Scan for "_MAJOR.MINOR.BUILD.REV_" (or digits.digits.digits.digits)
    for (size_t i = 0; i < filename.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(filename[i]))) continue;
        if (i > 0 && filename[i - 1] != '_' && filename[i - 1] != '-' && filename[i - 1] != '.') continue;
        uint32_t parts[4]{};
        size_t pos = i;
        bool ok = true;
        for (int k = 0; k < 4; ++k) {
            if (pos >= filename.size() || !std::isdigit(static_cast<unsigned char>(filename[pos]))) {
                ok = false;
                break;
            }
            uint64_t v = 0;
            while (pos < filename.size() && std::isdigit(static_cast<unsigned char>(filename[pos]))) {
                v = v * 10 + static_cast<uint64_t>(filename[pos] - '0');
                ++pos;
            }
            parts[k] = static_cast<uint32_t>(v);
            if (k < 3) {
                if (pos >= filename.size() || filename[pos] != '.') {
                    ok = false;
                    break;
                }
                ++pos;
            }
        }
        if (ok && parts[0] >= 10000) {
            for (int k = 0; k < 4; ++k) out[k] = parts[k];
            return true;
        }
    }
    return false;
}

std::optional<Fe3DownloadFile> select_best_lxp_download(const std::vector<Fe3DownloadFile>& files,
                                                        uint32_t os_build) {
    struct Candidate {
        size_t index = 0;
        bool has_ver = false;
        uint32_t ver[4]{};
        bool is_bundle = false;
    };

    std::vector<Candidate> cands;
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string low = to_lower_copy(files[i].file_name);
        if (low.find(".blockmap") != std::string::npos) continue;
        if (low.ends_with(".cab") || low.starts_with("abm_")) continue;
        // Skip encrypted Store packages (.eappx / .emsix) — cannot be sideloaded without Store license
        if (low.ends_with(".eappx") || low.ends_with(".emsix") ||
            low.ends_with(".eappxbundle") || low.ends_with(".emsixbundle")) {
            continue;
        }
        bool installable = low.ends_with(".appx") || low.ends_with(".msix") ||
                           low.ends_with(".appxbundle") || low.ends_with(".msixbundle") ||
                           low.empty();
        if (!installable) continue;

        Candidate c;
        c.index = i;
        c.has_ver = parse_package_version_quad(files[i].file_name, c.ver);
        c.is_bundle = low.ends_with(".appxbundle") || low.ends_with(".msixbundle");
        cands.push_back(c);
    }

    if (cands.empty()) return std::nullopt;

    auto ver_greater = [](const uint32_t a[4], const uint32_t b[4]) {
        for (int k = 0; k < 4; ++k) {
            if (a[k] != b[k]) return a[k] > b[k];
        }
        return false;
    };

    const uint32_t target_build = os_build ? os_build : 26100;
    const Candidate* best_le = nullptr;
    const Candidate* best_any = nullptr;

    for (const auto& c : cands) {
        if (c.has_ver && c.ver[0] <= target_build) {
            if (!best_le || ver_greater(c.ver, best_le->ver) ||
                (c.ver[0] == best_le->ver[0] && c.ver[1] == best_le->ver[1] &&
                 c.ver[2] == best_le->ver[2] && c.ver[3] == best_le->ver[3] &&
                 c.is_bundle && !best_le->is_bundle)) {
                best_le = &c;
            }
        }
        if (!best_any) {
            best_any = &c;
        } else if (c.has_ver && !best_any->has_ver) {
            best_any = &c;
        } else if (c.has_ver && best_any->has_ver) {
            // If all builds are above target_build, prefer the closest major build with highest minor/rev
            if (c.ver[0] < best_any->ver[0] ||
                (c.ver[0] == best_any->ver[0] && ver_greater(c.ver, best_any->ver))) {
                best_any = &c;
            }
        }
    }

    const Candidate* chosen = best_le ? best_le : best_any;
    return files[chosen->index];
}

std::string build_intl_unattend_xml(const SyncOptions& opts, const std::string& keyboard_id) {
    std::ostringstream os;
    os << R"(<gs:GlobalizationServices xmlns:gs="urn:longhornGlobalizationUnattend">)" << "\n"
       << "  <gs:UserList>\n"
       << R"(    <gs:User UserID="Current" CopySettingsToDefaultUserAcct=")"
       << (opts.copy_to_new_users ? "true" : "false")
       << R"(" CopySettingsToSystemAcct=")"
       << (opts.copy_to_welcome_screen ? "true" : "false")
       << R"(" />)" << "\n"
       << "  </gs:UserList>\n"
       << "  <gs:MUILanguagePreferences>\n"
       << R"(    <gs:MUILanguage Value=")" << xml_escape(opts.target_bcp47) << R"(" />)" << "\n";
    if (!opts.fallback_bcp47.empty() && opts.fallback_bcp47 != opts.target_bcp47) {
        os << R"(    <gs:MUIFallback Value=")" << xml_escape(opts.fallback_bcp47) << R"(" />)" << "\n";
    }
    os << "  </gs:MUILanguagePreferences>\n"
       << "  <gs:UserLocale>\n"
       << R"(    <gs:Locale Name=")" << xml_escape(opts.target_bcp47) << R"(" SetAsCurrent="true" />)" << "\n"
       << "  </gs:UserLocale>\n";
    if (opts.set_system_locale) {
        os << R"(  <gs:SystemLocale Name=")" << xml_escape(opts.target_bcp47) << R"(" />)" << "\n";
    }
    if (opts.add_keyboard && !keyboard_id.empty()) {
        os << "  <gs:InputPreferences>\n"
           << R"(    <gs:InputLanguageID Action="add" ID=")" << xml_escape(keyboard_id)
           << R"(" Default="true" />)" << "\n"
           << "  </gs:InputPreferences>\n";
    }
    os << "</gs:GlobalizationServices>\n";
    return os.str();
}

std::optional<std::string> parse_office_version_descriptor(const std::string& xml) {
    // VersionDescriptor.xml contains: <Available Build="16.0.18324.20194" ... />
    size_t pos = xml.find("<Available");
    if (pos == std::string::npos) return std::nullopt;
    size_t gt = xml.find('>', pos);
    if (gt == std::string::npos) return std::nullopt;
    return extract_attr(xml.substr(pos, gt - pos + 1), "Build");
}

std::vector<OfficeDeltaFile> build_office_language_delta_files(
    const OfficeC2RInfo& office,
    const std::string& culture,
    uint32_t lcid,
    bool proofing_only) {
    std::vector<OfficeDeltaFile> out;
    if (office.cdn_base_url.empty() || office.version.empty()) return out;

    std::string base = office.cdn_base_url;
    while (!base.empty() && base.back() == '/') base.pop_back();

    const bool is_x86 = (to_lower_copy(office.platform) == "x86");
    const std::string bits = is_x86 ? "32" : "64";
    const std::string arch_name = is_x86 ? "x86" : "x64";
    const std::string ver = office.version;
    const std::string cult = to_lower_copy(culture);
    const std::string lcid_str = std::to_string(lcid);

    auto add = [&](const std::string& rel, const std::string& fname, bool required) {
        OfficeDeltaFile f;
        f.relative_path = rel;
        f.url = base + "/office/data/" + rel;
        f.file_name = fname;
        f.required = required;
        out.push_back(std::move(f));
    };

    // Version descriptor CAB + neutral metadata CABs
    add("v" + bits + "_" + ver + ".cab", "v" + bits + "_" + ver + ".cab", true);
    add(ver + "/i" + bits + "0.cab", "i" + bits + "0.cab", true);
    add(ver + "/s" + bits + "0.cab", "s" + bits + "0.cab", true);

    // Language-specific descriptor & resource CABs
    add(ver + "/i" + bits + lcid_str + ".cab", "i" + bits + lcid_str + ".cab", true);
    add(ver + "/s" + bits + lcid_str + ".cab", "s" + bits + lcid_str + ".cab", true);

    // Language stream payload (.dat)
    if (!proofing_only) {
        add(ver + "/stream." + arch_name + "." + cult + ".dat",
            "stream." + arch_name + "." + cult + ".dat", true);
    } else {
        // Proofing tools pull a compact subset; stream.<arch>.<cult>.dat or proofing cab
        add(ver + "/stream." + arch_name + "." + cult + ".dat",
            "stream." + arch_name + "." + cult + ".dat", false);
    }

    return out;
}

std::string build_office_c2r_add_cmdline(
    const OfficeC2RInfo& office,
    const std::string& local_cache_root,
    const std::string& culture,
    bool proofing_only,
    bool force_app_shutdown) {
    const std::string plat = office.platform.empty() ? "x64" : to_lower_copy(office.platform);
    const std::string cult = to_lower_copy(culture);
    const std::string product = proofing_only
        ? ("ProofingTools.16_" + cult + "_x-none")
        : ("LanguagePack.16_" + cult + "_x-none");

    std::ostringstream os;
    os << "scenario=install scenariosubtype=ODT";
    if (!local_cache_root.empty()) {
        os << " sourcetype=Local baseurl=\"" << local_cache_root << "\"";
    } else if (!office.cdn_base_url.empty()) {
        os << " sourcetype=CDN baseurl=\"" << office.cdn_base_url << "\"";
    }
    os << " platform=" << plat
       << " version.16=" << (office.version.empty() ? "16.0" : office.version)
       << " culture=" << cult
       << " productstoadd=" << product
       << " DisplayLevel=False"
       << " forceappshutdown=" << (force_app_shutdown ? "True" : "False");
    return os.str();
}

std::string build_office_c2r_remove_cmdline(
    const std::string& product_id,
    const std::string& culture,
    bool force_app_shutdown) {
    const std::string cult = to_lower_copy(culture);
    std::ostringstream os;
    os << "scenario=install scenariosubtype=ARP sourcetype=None"
       << " productstoremove=" << product_id << ".16_" << cult << "_x-none"
       << " culture=" << cult
       << " version.16=16.0"
       << " DisplayLevel=False"
       << " forceappshutdown=" << (force_app_shutdown ? "True" : "False");
    return os.str();
}

} // namespace ls
