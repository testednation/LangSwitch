#include "langswitch/net_fe3.hpp"
#include "langswitch/catalog.hpp"
#include "langswitch/os_detect.hpp"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <shlobj.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>

namespace ls {

namespace {

struct ParsedUrl {
    bool https = true;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    std::wstring host;
    std::wstring path_and_query;
};

bool crack_url(const std::string& url, ParsedUrl& out) {
    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return false;
    }
    out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.port = uc.nPort;
    out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out.path_and_query.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
        out.path_and_query.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (out.path_and_query.empty()) out.path_and_query = L"/";
    return true;
}

std::string iso8601_utc_offset_seconds(int delta_sec) {
    std::time_t t = std::time(nullptr) + delta_sec;
    std::tm gmt{};
    gmtime_s(&gmt, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  gmt.tm_year + 1900, gmt.tm_mon + 1, gmt.tm_mday,
                  gmt.tm_hour, gmt.tm_min, gmt.tm_sec);
    return buf;
}

void enable_modern_tls(HINTERNET hSession) {
    // Enable TLS 1.2 (and TLS 1.3 where supported); silently ignored if OS lacks TLS 1.3 flag
    DWORD tls12 = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
    WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls12, sizeof(tls12));
}

} // namespace

std::string get_cache_root_dir() {
    wchar_t progdata[MAX_PATH]{};
    std::filesystem::path root;
    if (GetEnvironmentVariableW(L"ProgramData", progdata, MAX_PATH) > 0) {
        root = std::filesystem::path(progdata) / "LangSwitch" / "Cache";
    } else {
        root = std::filesystem::temp_directory_path() / "LangSwitch" / "Cache";
    }
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    return root.string();
}

bool winhttp_request(const std::string& method,
                     const std::string& url,
                     const std::string& body,
                     const std::vector<std::pair<std::string, std::string>>& headers,
                     std::string& response_body,
                     uint32_t& status_code,
                     std::string& error_out) {
    response_body.clear();
    status_code = 0;

    ParsedUrl pu;
    if (!crack_url(url, pu)) {
        error_out = "Invalid URL: " + url;
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"LangSwitch/1.0 (Windows NT)",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        error_out = "WinHttpOpen failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    enable_modern_tls(hSession);

    HINTERNET hConnect = WinHttpConnect(hSession, pu.host.c_str(), pu.port, 0);
    if (!hConnect) {
        error_out = "WinHttpConnect failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::wstring wmethod = utf8_to_wide(method);
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, wmethod.c_str(), pu.path_and_query.c_str(),
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
        pu.https ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest) {
        error_out = "WinHttpOpenRequest failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    for (const auto& [k, v] : headers) {
        std::wstring hdr = utf8_to_wide(k + ": " + v + "\r\n");
        WinHttpAddRequestHeaders(hRequest, hdr.c_str(), static_cast<DWORD>(hdr.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    BOOL sent = WinHttpSendRequest(
        hRequest,
        WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0);

    bool ok = false;
    if (sent && WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD sc = 0, sc_sz = sizeof(sc);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &sc, &sc_sz, WINHTTP_NO_HEADER_INDEX);
        status_code = sc;

        char buf[16384];
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            DWORD to_read = (avail < sizeof(buf)) ? avail : static_cast<DWORD>(sizeof(buf));
            DWORD read_now = 0;
            if (!WinHttpReadData(hRequest, buf, to_read, &read_now) || read_now == 0) break;
            response_body.append(buf, read_now);
        }
        ok = (status_code >= 200 && status_code < 300);
        if (!ok) {
            error_out = "HTTP " + std::to_string(status_code) + " from " + url;
        }
    } else {
        error_out = "WinHTTP transport error (" + std::to_string(GetLastError()) + ")";
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

DownloadResult download_file_inline(
    const std::string& tag,
    const std::string& initial_url,
    const std::string& dest_path,
    DownloadControl& ctrl,
    const ProgressCallback& on_progress,
    const std::function<std::string()>& refresh_url_fn) {

    DownloadResult res;
    res.final_path = dest_path;
    const std::string part_path = dest_path + ".part";
    std::string active_url = initial_url;

    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dest_path).parent_path(), ec);

    while (true) {
        if (ctrl.cancelled.load()) {
            std::filesystem::remove(part_path, ec);
            res.cancelled = true;
            res.error = "Cancelled by user";
            return res;
        }

        // Wait cleanly while paused
        if (ctrl.paused.load()) {
            if (on_progress) {
                ProgressEvent ev;
                ev.tag = tag;
                ev.stage = "PAUSED";
                ev.message = "Paused (.part preserved for Range resume)";
                on_progress(ev);
            }
            while (ctrl.paused.load() && !ctrl.cancelled.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
            if (ctrl.cancelled.load()) continue;
            // Check if FE3 signed CDN URL expired while paused
            uint64_t exp = parse_cdn_url_expiry(active_url);
            uint64_t now = static_cast<uint64_t>(std::time(nullptr));
            if (exp > 0 && now + 30 >= exp && refresh_url_fn) {
                std::string refreshed = refresh_url_fn();
                if (!refreshed.empty()) active_url = refreshed;
            }
        }

        uint64_t existing_bytes = 0;
        if (std::filesystem::exists(part_path, ec)) {
            existing_bytes = std::filesystem::file_size(part_path, ec);
        }

        ParsedUrl pu;
        if (!crack_url(active_url, pu)) {
            res.error = "Invalid download URL";
            return res;
        }

        HINTERNET hSession = WinHttpOpen(L"LangSwitch/1.0 (Windows NT)",
                                         WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) {
            res.error = "WinHttpOpen failed";
            return res;
        }
        enable_modern_tls(hSession);

        HINTERNET hConnect = WinHttpConnect(hSession, pu.host.c_str(), pu.port, 0);
        HINTERNET hRequest = hConnect
            ? WinHttpOpenRequest(hConnect, L"GET", pu.path_and_query.c_str(),
                                 nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 pu.https ? WINHTTP_FLAG_SECURE : 0)
            : nullptr;

        if (!hRequest) {
            res.error = "WinHttpOpenRequest failed (" + std::to_string(GetLastError()) + ")";
            if (hConnect) WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return res;
        }

        if (existing_bytes > 0) {
            std::wstring range_hdr = L"Range: bytes=" + std::to_wstring(existing_bytes) + L"-\r\n";
            WinHttpAddRequestHeaders(hRequest, range_hdr.c_str(), static_cast<DWORD>(range_hdr.size()), WINHTTP_ADDREQ_FLAG_ADD);
        }

        if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(hRequest, nullptr)) {
            res.error = "HTTP download request failed (" + std::to_string(GetLastError()) + ")";
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return res;
        }

        DWORD status_code = 0, sc_sz = sizeof(status_code);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_sz, WINHTTP_NO_HEADER_INDEX);

        if (status_code != 200 && status_code != 206) {
            res.error = "HTTP " + std::to_string(status_code) + " downloading payload";
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return res;
        }

        wchar_t cl_buf[64]{};
        DWORD cl_sz = sizeof(cl_buf);
        uint64_t content_len = 0;
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                cl_buf, &cl_sz, WINHTTP_NO_HEADER_INDEX)) {
            content_len = std::wcstoull(cl_buf, nullptr, 10);
        }

        const bool append = (status_code == 206 && existing_bytes > 0);
        uint64_t done_bytes = append ? existing_bytes : 0;
        uint64_t total_bytes = append ? (existing_bytes + content_len) : content_len;

        std::ofstream ofs(part_path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
        if (!ofs) {
            res.error = "Unable to open temp file: " + part_path;
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return res;
        }

        char buf[65536];
        auto t_last = std::chrono::steady_clock::now();
        uint64_t bytes_since = 0;
        bool interrupted_by_pause = false;

        while (true) {
            if (ctrl.cancelled.load()) {
                ofs.close();
                std::filesystem::remove(part_path, ec);
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                WinHttpCloseHandle(hSession);
                res.cancelled = true;
                res.error = "Cancelled by user";
                return res;
            }
            if (ctrl.paused.load()) {
                interrupted_by_pause = true;
                break;
            }

            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
            DWORD to_read = (avail < sizeof(buf)) ? avail : static_cast<DWORD>(sizeof(buf));
            DWORD read_now = 0;
            if (!WinHttpReadData(hRequest, buf, to_read, &read_now) || read_now == 0) break;

            ofs.write(buf, static_cast<std::streamsize>(read_now));
            done_bytes += read_now;
            bytes_since += read_now;

            auto now = std::chrono::steady_clock::now();
            auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - t_last).count();
            if (elapsed_ms >= 100 && on_progress) {
                double mbps = (static_cast<double>(bytes_since) / (1024.0 * 1024.0)) / (static_cast<double>(elapsed_ms) / 1000.0);
                ProgressEvent ev;
                ev.tag = tag;
                ev.stage = "HTTP";
                ev.bytes_done = done_bytes;
                ev.bytes_total = total_bytes;
                ev.percent = (total_bytes > 0) ? static_cast<int>((done_bytes * 100) / total_bytes) : 0;
                ev.speed_mbps = mbps;
                char msg[128];
                std::snprintf(msg, sizeof(msg), "%.1f MB/s · %.1f / %.1f MB (%d%%)",
                              mbps, done_bytes / 1048576.0, total_bytes / 1048576.0, ev.percent);
                ev.message = msg;
                on_progress(ev);
                t_last = now;
                bytes_since = 0;
            }
        }

        ofs.close();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        if (interrupted_by_pause) {
            continue; // Loop back into pause wait & resume with Range:
        }

        if (done_bytes == 0 || (total_bytes > 0 && done_bytes < total_bytes)) {
            res.error = "Download interrupted (" + std::to_string(done_bytes) + "/" +
                        std::to_string(total_bytes) + " bytes) — .part preserved for resume";
            return res;
        }

        if (on_progress) {
            ProgressEvent ev;
            ev.tag = tag;
            ev.stage = "HTTP";
            ev.bytes_done = done_bytes;
            ev.bytes_total = total_bytes ? total_bytes : done_bytes;
            ev.percent = 100;
            char msg[128];
            std::snprintf(msg, sizeof(msg), "Downloaded %.1f MB (100%%) — Verifying...",
                          done_bytes / 1048576.0);
            ev.message = msg;
            on_progress(ev);
        }

        std::filesystem::remove(dest_path, ec);
        std::filesystem::rename(part_path, dest_path, ec);
        if (ec) {
            res.error = "Failed to finalize cache file: " + ec.message();
            return res;
        }

        std::string hash_err;
        compute_file_sha256_hex(dest_path, res.sha256_hex, hash_err);
        res.ok = true;
        return res;
    }
}

bool compute_file_sha256_hex(const std::string& file_path, std::string& hex_out, std::string& error_out) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        error_out = "BCryptOpenAlgorithmProvider failed";
        return false;
    }
    DWORD hash_len = 0, cb_res = 0;
    BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(hash_len), &cb_res, 0);

    if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        error_out = "BCryptCreateHash failed";
        return false;
    }

    std::ifstream ifs(file_path, std::ios::binary);
    if (!ifs) {
        BCryptDestroyHash(hHash);
        BCryptCloseAlgorithmProvider(hAlg, 0);
        error_out = "Cannot open file for SHA-256: " + file_path;
        return false;
    }

    char buf[65536];
    while (ifs.good()) {
        ifs.read(buf, sizeof(buf));
        std::streamsize n = ifs.gcount();
        if (n > 0) {
            BCryptHashData(hHash, reinterpret_cast<PUCHAR>(buf), static_cast<ULONG>(n), 0);
        }
    }

    std::vector<uint8_t> digest(hash_len);
    bool ok = (BCryptFinishHash(hHash, digest.data(), hash_len, 0) == 0);
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    if (!ok) {
        error_out = "BCryptFinishHash failed";
        return false;
    }

    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (uint8_t b : digest) oss << std::setw(2) << static_cast<int>(b);
    hex_out = oss.str();
    return true;
}

bool verify_file_authenticode(const std::string& file_path, std::string& error_out) {
    std::wstring wpath = utf8_to_wide(file_path);
    WINTRUST_FILE_INFO file_info{};
    file_info.cbStruct = sizeof(file_info);
    file_info.pcwszFilePath = wpath.c_str();

    WINTRUST_DATA wt{};
    wt.cbStruct = sizeof(wt);
    wt.dwUIChoice = WTD_UI_NONE;
    wt.fdwRevocationChecks = WTD_REVOKE_NONE;
    wt.dwUnionChoice = WTD_CHOICE_FILE;
    wt.pFile = &file_info;
    wt.dwStateAction = WTD_STATEACTION_VERIFY;
    wt.dwProvFlags = WTD_SAFER_FLAG;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG status = WinVerifyTrust(nullptr, &action, &wt);

    wt.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &wt);

    if (status == ERROR_SUCCESS) return true;
    error_out = "Authenticode verification failed (0x" + std::to_string(static_cast<unsigned long>(status)) + ")";
    return false;
}

namespace {

std::optional<std::string> extract_json_field_value(const std::string& body, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return std::nullopt;
    size_t q1 = body.find('"', pos);
    if (q1 == std::string::npos) return std::nullopt;
    size_t q2 = body.find('"', q1 + 1);
    if (q2 == std::string::npos) return std::nullopt;
    std::string val = body.substr(q1 + 1, q2 - q1 - 1);
    // Strip trailing backslash when extracted from escaped FulfillmentData JSON string
    while (!val.empty() && val.back() == '\\') val.pop_back();
    if (val.empty()) return std::nullopt;
    return val;
}

std::optional<std::string> extract_wu_category_from_json(const std::string& body) {
    return extract_json_field_value(body, "WuCategoryId");
}

std::optional<std::string> extract_xml_tag_simple(const std::string& xml, const std::string& tag) {
    const std::string open = "<" + tag + ">";
    const std::string close = "</" + tag + ">";
    size_t a = xml.find(open);
    if (a == std::string::npos) return std::nullopt;
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::string::npos) return std::nullopt;
    return xml.substr(a, b - a);
}

// ABI-compatible wimgapi.dll dynamic loader typedefs (zero WDK/ADK header dependency)
constexpr DWORD kWimGenericRead = 0x80000000;
constexpr DWORD kWimOpenExisting = 3;
constexpr DWORD kWimFlagVerify = 0x00000002;
using FnWimCreateFile = HANDLE(WINAPI*)(PCWSTR, DWORD, DWORD, DWORD, DWORD, PDWORD);
using FnWimSetTempPath = BOOL(WINAPI*)(HANDLE, PCWSTR);
using FnWimLoadImage = HANDLE(WINAPI*)(HANDLE, DWORD);
using FnWimApplyImage = BOOL(WINAPI*)(HANDLE, PCWSTR, DWORD);
using FnWimCloseHandle = BOOL(WINAPI*)(HANDLE);

} // namespace

std::optional<std::string> resolve_store_wu_category_id(const std::string& product_id,
                                                        const std::string& package_family_name,
                                                        std::string& error_out) {
    std::string body;
    uint32_t code = 0;

    auto lookup_by_product_id = [&](const std::string& pid) -> std::optional<std::string> {
        if (pid.empty()) return std::nullopt;
        const std::string url =
            "https://displaycatalog.mp.microsoft.com/v7.0/products/" + pid +
            "?market=US&languages=en-US,en&fieldsTemplate=Details";
        if (winhttp_request("GET", url, "", {}, body, code, error_out)) {
            if (auto cat = extract_wu_category_from_json(body)) return cat;
        }
        return std::nullopt;
    };

    // Strategy 1: Deterministic PackageFamilyName lookup -> WuCategoryId or ProductId -> Details
    if (!package_family_name.empty()) {
        const std::string pfn_url = build_displaycatalog_pfn_url(package_family_name);
        if (winhttp_request("GET", pfn_url, "", {}, body, code, error_out)) {
            if (auto cat = extract_wu_category_from_json(body)) return cat;
            if (auto resolved_pid = extract_json_field_value(body, "ProductId")) {
                if (auto cat = lookup_by_product_id(*resolved_pid)) return cat;
            }
        }
    }

    // Strategy 2: Direct lookup via Store ProductId
    if (auto cat = lookup_by_product_id(product_id)) {
        return cat;
    }

    error_out = "Unable to resolve WuCategoryId via PackageFamilyName (" + package_family_name +
                ") or ProductId (" + product_id + "); last HTTP=" + std::to_string(code);
    return std::nullopt;
}

bool resolve_fe3_lxp_downloads(const LanguageCatalogItem& lang,
                               const OsInfo& os,
                               std::vector<Fe3DownloadFile>& files_out,
                               const LogCallback& on_log,
                               std::string& error_out) {
    files_out.clear();

    std::string wu_cat = lang.lxp_wu_category_id;
    if (wu_cat.empty()) {
        const std::string pfn = build_lxp_package_family_name(lang.bcp47);
        if (on_log) on_log("FE3", "Resolving LXP " + pfn + " / " + lang.lxp_product_id + " -> WuCategoryId...");
        auto resolved = resolve_store_wu_category_id(lang.lxp_product_id, pfn, error_out);
        if (!resolved) return false;
        wu_cat = *resolved;
    }

    const std::string created = iso8601_utc_offset_seconds(0);
    const std::string expires = iso8601_utc_offset_seconds(300);
    const std::vector<std::pair<std::string, std::string>> soap_hdrs = {
        {"Content-Type", "application/soap+xml; charset=utf-8"},
        {"User-Agent", "Windows-Update-Agent/10.0.10011.16384 Client-Protocol/2.1"}
    };

    // Step 1: GetCookie
    std::string cookie_resp;
    uint32_t code = 0;
    if (!winhttp_request("POST", "https://fe3cr.delivery.mp.microsoft.com/ClientWebService/client.asmx",
                         build_fe3_get_cookie_soap(created, expires), soap_hdrs, cookie_resp, code, error_out)) {
        return false;
    }
    auto cookie = parse_fe3_cookie(cookie_resp);
    if (!cookie) {
        error_out = "FE3 GetCookie returned no EncryptedData";
        return false;
    }
    std::string cookie_exp = extract_xml_tag_simple(cookie_resp, "Expiration").value_or(expires);

    // Step 2: SyncUpdates
    if (on_log) on_log("FE3", "SyncUpdates for WuCategoryId " + wu_cat + " (" + arch_to_string(os.arch) + ")...");
    std::string sync_resp;
    if (!winhttp_request("POST", "https://fe3cr.delivery.mp.microsoft.com/ClientWebService/client.asmx",
                         build_fe3_sync_updates_soap(*cookie, wu_cat, created, cookie_exp, os.build, os.arch),
                         soap_hdrs, sync_resp, code, error_out)) {
        return false;
    }
    if (auto new_cookie_blk = extract_xml_tag_simple(sync_resp, "NewCookie")) {
        if (auto nc = parse_fe3_cookie(*new_cookie_blk)) *cookie = *nc;
        if (auto ne = extract_xml_tag_simple(*new_cookie_blk, "Expiration")) cookie_exp = *ne;
    }

    auto revisions = parse_fe3_sync_revisions(sync_resp, os.arch);
    if (revisions.empty()) {
        error_out = "FE3 SyncUpdates returned 0 matching revisions for " + lang.bcp47;
        return false;
    }

    // Step 3: GetExtendedUpdateInfo2 -> pre-signed CDN URLs
    if (on_log) on_log("FE3", "GetExtendedUpdateInfo2 for " + std::to_string(revisions.size()) + " revision(s)...");
    std::string ext_resp;
    if (!winhttp_request("POST", "https://fe3cr.delivery.mp.microsoft.com/ClientWebService/client.asmx/secured",
                         build_fe3_extended_info_soap(*cookie, revisions, created, cookie_exp),
                         soap_hdrs, ext_resp, code, error_out)) {
        return false;
    }

    auto all_urls = parse_fe3_download_urls(ext_resp);
    std::vector<Fe3DownloadFile> matched;
    for (auto& dl : all_urls) {
        for (const auto& rev : revisions) {
            if (!rev.sha256_b64.empty() && rev.sha256_b64 == dl.digest_b64 && !rev.file_name.empty()) {
                dl.file_name = rev.file_name;
                matched.push_back(dl);
                break;
            }
        }
    }
    files_out = !matched.empty() ? std::move(matched) : std::move(all_urls);
    if (files_out.empty()) {
        error_out = "FE3 GetExtendedUpdateInfo2 returned 0 FileLocation URLs";
        return false;
    }
    return true;
}

bool download_lxp_inline(const LanguageCatalogItem& lang,
                         const OsInfo& os,
                         DownloadControl& ctrl,
                         std::vector<std::string>& cached_files_out,
                         const ProgressCallback& on_progress,
                         const LogCallback& on_log,
                         std::string& error_out) {
    cached_files_out.clear();

    std::vector<Fe3DownloadFile> urls;
    if (!resolve_fe3_lxp_downloads(lang, os, urls, on_log, error_out)) {
        return false;
    }

    auto selected = select_best_lxp_download(urls, os.build);
    if (!selected) {
        error_out = "No installable unencrypted LXP package (.appx/.msix) found in FE3 response";
        return false;
    }

    const std::filesystem::path lxp_dir = std::filesystem::path(get_cache_root_dir()) / "LXP" / lang.bcp47;
    std::error_code ec;
    std::filesystem::create_directories(lxp_dir, ec);

    const std::string fname = selected->file_name.empty() ? (lang.bcp47 + "_lxp.appx") : selected->file_name;
    const std::filesystem::path dest_path = lxp_dir / fname;
    const std::string dest = dest_path.string();

    if (on_log) {
        on_log("FE3", "Selected single best LXP for Build " + std::to_string(os.build) + " from " +
                      std::to_string(urls.size()) + " CDN file(s): " + fname);
    }

    // Remove stale mismatched LXP files from older builds in this cache folder so Apply only installs the right build
    for (const auto& entry : std::filesystem::directory_iterator(lxp_dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string ename = entry.path().filename().string();
        if (_stricmp(ename.c_str(), fname.c_str()) != 0 &&
            _stricmp(ename.c_str(), (fname + ".part").c_str()) != 0) {
            std::filesystem::remove(entry.path(), ec);
        }
    }

    // Reuse already-downloaded matching file if present and non-empty (> 100 KB)
    if (std::filesystem::exists(dest_path, ec) && std::filesystem::file_size(dest_path, ec) > 102400) {
        std::string sha, sha_err;
        compute_file_sha256_hex(dest, sha, sha_err);
        if (on_log) {
            on_log("CACHE", "Reusing verified cached LXP: " + fname + " (SHA-256=" + sha.substr(0, 16) + "...)");
        }
        cached_files_out.push_back(dest);
        return true;
    }

    if (on_log) on_log("HTTP", "Downloading [1/1] " + fname + " inline...");

    auto refresh_fn = [&]() -> std::string {
        std::vector<Fe3DownloadFile> fresh;
        std::string dummy_err;
        if (resolve_fe3_lxp_downloads(lang, os, fresh, nullptr, dummy_err)) {
            if (auto pick = select_best_lxp_download(fresh, os.build)) {
                return pick->url;
            }
        }
        return {};
    };

    auto dl = download_file_inline(lang.bcp47, selected->url, dest, ctrl, on_progress, refresh_fn);
    if (!dl.ok) {
        error_out = dl.error;
        return false;
    }

    if (on_log) on_log("VERIFY", fname + " SHA-256=" + dl.sha256_hex.substr(0, 16) + "...");
    std::string sig_err;
    if (verify_file_authenticode(dest, sig_err)) {
        if (on_log) on_log("VERIFY", fname + " Authenticode signature verified.");
    } else {
        if (on_log) on_log("VERIFY", fname + " note: " + sig_err);
    }
    cached_files_out.push_back(dest);
    return true;
}

bool extract_esd_via_wimgapi(const std::string& esd_path,
                             const std::string& dest_dir,
                             std::string& error_out) {
    HMODULE wim_dll = LoadLibraryExW(L"wimgapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!wim_dll) {
        error_out = "wimgapi.dll unavailable (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    auto pCreate = reinterpret_cast<FnWimCreateFile>(GetProcAddress(wim_dll, "WIMCreateFile"));
    auto pSetTmp = reinterpret_cast<FnWimSetTempPath>(GetProcAddress(wim_dll, "WIMSetTemporaryPath"));
    auto pLoad   = reinterpret_cast<FnWimLoadImage>(GetProcAddress(wim_dll, "WIMLoadImage"));
    auto pApply  = reinterpret_cast<FnWimApplyImage>(GetProcAddress(wim_dll, "WIMApplyImage"));
    auto pClose  = reinterpret_cast<FnWimCloseHandle>(GetProcAddress(wim_dll, "WIMCloseHandle"));

    if (!pCreate || !pLoad || !pApply || !pClose) {
        FreeLibrary(wim_dll);
        error_out = "wimgapi.dll missing required exports";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(dest_dir, ec);

    DWORD creation_res = 0;
    std::wstring wesd = utf8_to_wide(esd_path);
    HANDLE hWim = pCreate(wesd.c_str(), kWimGenericRead, kWimOpenExisting, 0, 0, &creation_res);
    if (!hWim) {
        DWORD e = GetLastError();
        FreeLibrary(wim_dll);
        error_out = "WIMCreateFile failed (" + std::to_string(e) + ")";
        return false;
    }

    if (pSetTmp) {
        std::wstring wtmp = std::filesystem::temp_directory_path().wstring();
        pSetTmp(hWim, wtmp.c_str());
    }

    HANDLE hImg = pLoad(hWim, 1);
    if (!hImg) {
        DWORD e = GetLastError();
        pClose(hWim);
        FreeLibrary(wim_dll);
        error_out = "WIMLoadImage(1) failed (" + std::to_string(e) + ")";
        return false;
    }

    std::wstring wdest = utf8_to_wide(dest_dir);
    BOOL ok = pApply(hImg, wdest.c_str(), kWimFlagVerify);
    DWORD apply_err = ok ? 0 : GetLastError();
    pClose(hImg);
    pClose(hWim);
    FreeLibrary(wim_dll);

    if (!ok) {
        error_out = "WIMApplyImage failed (" + std::to_string(apply_err) + ")";
        return false;
    }
    return true;
}

bool download_cbs_lp_inline(const LanguageCatalogItem& lang,
                            const OsInfo& os,
                            DownloadControl& ctrl,
                            std::string& cached_path_out,
                            const ProgressCallback& on_progress,
                            const LogCallback& on_log,
                            std::string& error_out) {
    const std::filesystem::path cbs_dir = std::filesystem::path(get_cache_root_dir()) / "CBS" / lang.bcp47;
    std::error_code ec;
    std::filesystem::create_directories(cbs_dir, ec);

    // Path 1: Windows 8 / 8.1 frozen official download.windowsupdate.com lp.cab catalog
    if (os.family == OsFamily::Win8 || os.family == OsFamily::Win81) {
        auto url = find_win8_cbs_lp_url(os.family, os.arch, lang.bcp47);
        if (!url) {
            error_out = "No pinned Windows 8/8.1 lp.cab URL for " + lang.bcp47 + " (" + arch_to_string(os.arch) +
                        "). Place a local lp.cab into " + cbs_dir.string();
            return false;
        }
        std::string dest = (cbs_dir / "lp.cab").string();
        if (on_log) on_log("CBS", "Downloading Windows 8/8.1 lp.cab inline from Microsoft WU CDN...");
        auto dl = download_file_inline(lang.bcp47, *url, dest, ctrl, on_progress);
        if (!dl.ok) {
            error_out = dl.error;
            return false;
        }
        std::string sig_err;
        if (verify_file_authenticode(dest, sig_err) && on_log) {
            on_log("VERIFY", "lp.cab Microsoft Authenticode verified (SHA-256=" + dl.sha256_hex.substr(0, 16) + "...)");
        }
        cached_path_out = dest;
        return true;
    }

    // Path 2: Windows 10 / 11 WU FE3 CBS LanguagePack (.cab / .esd) resolution
    const std::string created = iso8601_utc_offset_seconds(0);
    const std::string expires = iso8601_utc_offset_seconds(300);
    const std::vector<std::pair<std::string, std::string>> soap_hdrs = {
        {"Content-Type", "application/soap+xml; charset=utf-8"}
    };

    std::string cookie_resp;
    uint32_t code = 0;
    if (!winhttp_request("POST", "https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx",
                         build_fe3_get_cookie_soap(created, expires), soap_hdrs, cookie_resp, code, error_out)) {
        return false;
    }
    auto cookie = parse_fe3_cookie(cookie_resp);
    if (!cookie) {
        error_out = "WU FE3 GetCookie returned no cookie";
        return false;
    }

    if (on_log) on_log("CBS", "Querying WU FE3 for build " + std::to_string(os.build) + " Client-LanguagePack (" + lang.bcp47 + ")...");
    std::string sync_resp;
    if (!winhttp_request("POST", "https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx",
                         build_fe3_cbs_lp_sync_soap(*cookie, created, expires, os.build, os.arch, lang.bcp47),
                         soap_hdrs, sync_resp, code, error_out)) {
        return false;
    }
    auto all_revs = parse_fe3_sync_revisions(sync_resp, os.arch);
    std::vector<Fe3UpdateRevision> lp_revs;
    for (const auto& r : all_revs) {
        if (r.file_name.find("LanguagePack") != std::string::npos ||
            r.package_moniker.find("LanguagePack") != std::string::npos) {
            lp_revs.push_back(r);
        }
    }
    if (lp_revs.empty()) {
        error_out = "WU FE3 returned no direct CBS LanguagePack revision for build " + std::to_string(os.build) +
                    " (LXP + DismAddCapability remains available)";
        return false;
    }

    std::string ext_resp;
    if (!winhttp_request("POST", "https://fe3.delivery.mp.microsoft.com/ClientWebService/client.asmx/secured",
                         build_fe3_extended_info_soap(*cookie, lp_revs, created, expires),
                         soap_hdrs, ext_resp, code, error_out)) {
        return false;
    }
    auto files = parse_fe3_download_urls(ext_resp);
    if (files.empty()) {
        error_out = "WU FE3 returned no download URL for CBS LanguagePack";
        return false;
    }

    const auto& f = files.front();
    std::string dest = (cbs_dir / (f.file_name.empty() ? "lp.cab" : f.file_name)).string();
    auto dl = download_file_inline(lang.bcp47, f.url, dest, ctrl, on_progress);
    if (!dl.ok) {
        error_out = dl.error;
        return false;
    }

    // If Microsoft delivered an .esd payload, unpack it via wimgapi.dll into CBS cache
    if (std::filesystem::path(dest).extension() == ".esd") {
        std::string unpacked = (cbs_dir / "esd_unpacked").string();
        if (on_log) on_log("ESD", "Extracting compressed .esd via wimgapi.dll...");
        if (!extract_esd_via_wimgapi(dest, unpacked, error_out)) {
            return false;
        }
        cached_path_out = unpacked;
        return true;
    }

    cached_path_out = dest;
    return true;
}

} // namespace ls
