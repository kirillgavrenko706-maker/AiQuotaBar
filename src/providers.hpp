#pragma once
#include "json.hpp"
#include "http.hpp"
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <ctime>
#include <cmath>
#include <algorithm>

namespace quota {

enum class ProviderId { Codex, Claude, Antigravity };
enum class Status { Ok, Warning, Limited, NeedsSetup, Unavailable };

struct BarRow {
    std::wstring label;       // e.g. L"5 часов", L"Неделя"
    double remainingPct = 0;  // 0..100
    std::wstring resetText;   // e.g. L"через 3ч 33м · 21:28" or L"27 дек, 00:55"
};

struct AgentQuota {
    ProviderId id = ProviderId::Codex;
    std::wstring name;
    std::wstring badge;
    Status status = Status::Unavailable;
    bool hasPrimary = false;
    double primaryRemainingPct = 0.0;
    std::wstring subtitle;     // compact note when NeedsSetup / Unavailable
    std::wstring actionLabel;  // compact pill button label e.g. L"Войти", L"Установить"
    std::wstring actionCmd;
    std::vector<BarRow> bars;
    time_t updatedAt = 0;
};

inline std::wstring get_user_profile() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::wstring(buf, n);
    return L"";
}

inline std::string read_file_utf8(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return "";
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

inline Status status_from_remaining(double rem) {
    if (rem <= 5.0) return Status::Limited;
    if (rem <= 25.0) return Status::Warning;
    return Status::Ok;
}

inline std::wstring format_reset_short(time_t resetEpoch, bool ru = true) {
    if (resetEpoch <= 0) return L"";
    time_t now = std::time(nullptr);
    long long diff = (long long)resetEpoch - (long long)now;

    struct tm localTm{};
    localtime_s(&localTm, &resetEpoch);
    struct tm nowTm{};
    localtime_s(&nowTm, &now);

    static const wchar_t* monthsRu[12] = {
        L"янв", L"фев", L"мар", L"апр", L"май", L"июн",
        L"июл", L"авг", L"сен", L"окт", L"ноя", L"дек"
    };
    static const wchar_t* monthsEn[12] = {
        L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
        L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"
    };
    const wchar_t** months = ru ? monthsRu : monthsEn;

    wchar_t clockBuf[64]{};
    if (localTm.tm_year == nowTm.tm_year && localTm.tm_yday == nowTm.tm_yday) {
        swprintf(clockBuf, 64, L"%02d:%02d", localTm.tm_hour, localTm.tm_min);
    } else {
        swprintf(clockBuf, 64, L"%d %ls, %02d:%02d",
            localTm.tm_mday, months[std::clamp(localTm.tm_mon, 0, 11)],
            localTm.tm_hour, localTm.tm_min);
    }

    if (diff <= 45) return std::wstring(ru ? L"скоро · " : L"soon · ") + clockBuf;

    wchar_t out[64]{};
    if (diff >= 86400) {
        return clockBuf;
    } else if (diff >= 3600) {
        int h = (int)(diff / 3600);
        int m = (int)((diff % 3600) / 60);
        if (ru) {
            if (m > 0) swprintf(out, 64, L"через %dч %dм · %ls", h, m, clockBuf);
            else swprintf(out, 64, L"через %dч · %ls", h, clockBuf);
        } else {
            if (m > 0) swprintf(out, 64, L"in %dh %dm · %ls", h, m, clockBuf);
            else swprintf(out, 64, L"in %dh · %ls", h, clockBuf);
        }
    } else {
        int m = std::max(1, (int)((diff + 59) / 60));
        swprintf(out, 64, ru ? L"через %dм · %ls" : L"in %dm · %ls", m, clockBuf);
    }
    return out;
}

inline std::wstring format_freshness(time_t updatedAt, bool ru = true) {
    if (updatedAt <= 0) return ru ? L"обновление…" : L"updating…";
    long long diff = (long long)std::time(nullptr) - (long long)updatedAt;
    if (diff < 45) return ru ? L"только что" : L"just now";
    if (diff < 3600) {
        wchar_t b[32]{};
        swprintf(b, 32, ru ? L"%lld мин назад" : L"%lldm ago", diff / 60);
        return b;
    }
    wchar_t b[32]{};
    swprintf(b, 32, ru ? L"%lld ч назад" : L"%lldh ago", diff / 3600);
    return b;
}

inline time_t parse_iso8601_utc(const std::string& iso) {
    if (iso.size() < 19) return 0;
    int Y = 0, M = 0, D = 0, h = 0, m = 0, s = 0;
    if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s) != 6)
        return 0;
    struct tm t{};
    t.tm_year = Y - 1900;
    t.tm_mon = M - 1;
    t.tm_mday = D;
    t.tm_hour = h;
    t.tm_min = m;
    t.tm_sec = s;
    return _mkgmtime(&t);
}

inline time_t parse_flexible_ts(const minijson::Value& obj, const std::string& key) {
    auto v = obj.get(key);
    if (!v) return 0;
    if (v->is_number() && v->n > 0) {
        long long n = (long long)v->n;
        return n > 10000000000LL ? (time_t)(n / 1000) : (time_t)n;
    }
    if (v->is_string()) return parse_iso8601_utc(v->s);
    return 0;
}

inline std::wstring window_label_from_seconds(long long sec, bool ru = true) {
    if (sec >= 86400 * 6) return ru ? L"Неделя" : L"Weekly";
    if (sec >= 86400) {
        wchar_t b[32]{};
        swprintf(b, 32, ru ? L"%lld дн" : L"%lldd", sec / 86400);
        return b;
    }
    if (sec == 18000) return ru ? L"5 часов" : L"5 hours";
    if (sec >= 3600) {
        wchar_t b[32]{};
        swprintf(b, 32, ru ? L"%lld ч" : L"%lldh", sec / 3600);
        return b;
    }
    return ru ? L"Окно" : L"Window";
}

// ======================= CODEX PROVIDER =======================
inline AgentQuota fetch_codex(bool ru = true) {
    AgentQuota q;
    q.id = ProviderId::Codex;
    q.name = L"Codex";
    q.badge = L"OpenAI";
    q.updatedAt = std::time(nullptr);

    auto home = get_user_profile();
    auto codexDir = std::filesystem::path(home) / L".codex";
    auto authPath = codexDir / L"auth.json";

    // 1. Live HTTPS query using ~/.codex/auth.json (works with Codex completely closed)
    if (std::filesystem::exists(authPath)) {
        minijson::Value authJson;
        if (minijson::parse(read_file_utf8(authPath), authJson)) {
            if (auto tokens = authJson.get("tokens"); tokens && tokens->is_object()) {
                std::string accessToken = tokens->str("access_token");
                std::string accountId = tokens->str("account_id");
                if (!accessToken.empty()) {
                    std::vector<std::wstring> hdrs = {
                        L"Authorization: Bearer " + minihttp::utf8_to_wide(accessToken),
                        L"User-Agent: codex-cli"
                    };
                    if (!accountId.empty())
                        hdrs.push_back(L"ChatGPT-Account-Id: " + minihttp::utf8_to_wide(accountId));

                    auto resp = minihttp::request(L"GET", L"https://chatgpt.com/backend-api/wham/usage", hdrs);
                    minijson::Value data;
                    if (resp.status == 200 && minijson::parse(resp.body, data) && data.is_object()) {
                        std::string plan = data.str("plan_type", "plus");
                        if (!plan.empty()) plan[0] = (char)std::toupper((unsigned char)plan[0]);
                        q.badge = minihttp::utf8_to_wide(plan);

                        if (auto rl = data.get("rate_limit"); rl && rl->is_object()) {
                            bool reached = rl->boolean("limit_reached", false);

                            if (auto pw = rl->get("primary_window"); pw && pw->is_object()) {
                                double used = pw->num("used_percent", 0);
                                double rem = std::clamp(100.0 - used, 0.0, 100.0);
                                long long winSec = (long long)pw->num("limit_window_seconds", 18000);
                                time_t resetAt = parse_flexible_ts(*pw, "reset_at");
                                if (resetAt <= 0 && pw->has_num("reset_after_seconds"))
                                    resetAt = std::time(nullptr) + (time_t)pw->num("reset_after_seconds");
                                q.hasPrimary = true;
                                q.primaryRemainingPct = rem;
                                q.bars.push_back({ window_label_from_seconds(winSec, ru), rem, format_reset_short(resetAt, ru) });
                            }

                            if (auto sw = rl->get("secondary_window"); sw && sw->is_object()) {
                                double used = sw->num("used_percent", 0);
                                double rem = std::clamp(100.0 - used, 0.0, 100.0);
                                long long winSec = (long long)sw->num("limit_window_seconds", 604800);
                                time_t resetAt = parse_flexible_ts(*sw, "reset_at");
                                if (resetAt <= 0 && sw->has_num("reset_after_seconds"))
                                    resetAt = std::time(nullptr) + (time_t)sw->num("reset_after_seconds");
                                if (!q.hasPrimary) { q.hasPrimary = true; q.primaryRemainingPct = rem; }
                                else q.primaryRemainingPct = std::min(q.primaryRemainingPct, rem);
                                q.bars.push_back({ window_label_from_seconds(winSec, ru), rem, format_reset_short(resetAt, ru) });
                            }

                            q.status = (reached || (q.hasPrimary && q.primaryRemainingPct <= 5.0))
                                ? Status::Limited
                                : (q.hasPrimary ? status_from_remaining(q.primaryRemainingPct) : Status::Ok);
                            return q;
                        }
                    }
                }
            }
        }
    }

    // 2. Offline fallback: newest ~/.codex/sessions/**/*.jsonl
    auto sessDir = codexDir / L"sessions";
    if (std::filesystem::exists(sessDir)) {
        std::vector<std::filesystem::directory_entry> files;
        std::error_code ec;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(sessDir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == L".jsonl")
                files.push_back(entry);
        }
        std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
            std::error_code e1, e2;
            return a.last_write_time(e1) > b.last_write_time(e2);
        });

        for (size_t i = 0; i < std::min<size_t>(files.size(), 5); ++i) {
            std::ifstream ifs(files[i].path());
            std::string line, lastHit;
            while (std::getline(ifs, line)) {
                if (line.find("\"rate_limits\"") != std::string::npos)
                    lastHit = line;
            }
            if (lastHit.empty()) continue;

            minijson::Value obj;
            if (!minijson::parse(lastHit, obj)) continue;
            const minijson::Value* rl = nullptr;
            if (auto payload = obj.get("payload"); payload) rl = payload->get("rate_limits");
            if (!rl) rl = obj.get("rate_limits");
            if (!rl || !rl->is_object()) continue;

            time_t now = std::time(nullptr);
            if (auto p = rl->get("primary"); p && p->is_object()) {
                double used = p->num("used_percent", 0);
                time_t resetAt = parse_flexible_ts(*p, "resets_at");
                double rem = (resetAt > 0 && resetAt < now) ? 100.0 : std::clamp(100.0 - used, 0.0, 100.0);
                long long winSec = (long long)p->num("window_minutes", 300) * 60;
                q.hasPrimary = true;
                q.primaryRemainingPct = rem;
                q.bars.push_back({ window_label_from_seconds(winSec, ru), rem, format_reset_short(resetAt, ru) });
            }
            if (auto s = rl->get("secondary"); s && s->is_object()) {
                double used = s->num("used_percent", 0);
                time_t resetAt = parse_flexible_ts(*s, "resets_at");
                double rem = (resetAt > 0 && resetAt < now) ? 100.0 : std::clamp(100.0 - used, 0.0, 100.0);
                long long winSec = (long long)s->num("window_minutes", 10080) * 60;
                q.bars.push_back({ window_label_from_seconds(winSec, ru), rem, format_reset_short(resetAt, ru) });
            }
            if (q.hasPrimary) {
                q.badge = ru ? L"лог" : L"log";
                q.status = status_from_remaining(q.primaryRemainingPct);
                return q;
            }
        }
    }

    q.status = Status::NeedsSetup;
    q.subtitle = ru ? L"Не найден ~/.codex/auth.json" : L"Sign in to Codex CLI";
    return q;
}

// ======================= CLAUDE CODE PROVIDER (OFFICIAL OAUTH ONLY) =======================
inline AgentQuota fetch_claude(bool ru = true) {
    AgentQuota q;
    q.id = ProviderId::Claude;
    q.name = L"Claude Code";
    q.badge = L"Pro";
    q.updatedAt = std::time(nullptr);

    auto home = get_user_profile();
    auto credsPath = std::filesystem::path(home) / L".claude" / L".credentials.json";

    // Official Anthropic OAuth credentials (~/.claude/.credentials.json -> claudeAiOauth)
    if (std::filesystem::exists(credsPath)) {
        minijson::Value cj;
        if (minijson::parse(read_file_utf8(credsPath), cj)) {
            if (auto oa = cj.get("claudeAiOauth"); oa && oa->is_object()) {
                std::string tok = oa->str("accessToken");
                std::string sub = oa->str("subscriptionType", "Pro");
                if (!sub.empty()) sub[0] = (char)std::toupper((unsigned char)sub[0]);
                if (!tok.empty()) {
                    auto resp = minihttp::request(
                        L"GET",
                        L"https://api.anthropic.com/api/oauth/usage",
                        {
                            L"Authorization: Bearer " + minihttp::utf8_to_wide(tok),
                            L"anthropic-beta: oauth-2025-04-20",
                            L"User-Agent: claude-code"
                        });
                    minijson::Value data;
                    if (resp.status == 200 && minijson::parse(resp.body, data) && data.is_object()) {
                        q.badge = minihttp::utf8_to_wide(sub);
                        double sdRem = 100.0;
                        bool hasSd = false;
                        time_t sdRst = 0;
                        if (auto sd = data.get("seven_day"); sd && sd->is_object()) {
                            double util = sd->num("utilization", 0);
                            sdRem = std::clamp(100.0 - util, 0.0, 100.0);
                            sdRst = parse_flexible_ts(*sd, "resets_at");
                            hasSd = true;
                        }
                        if (auto fh = data.get("five_hour"); fh && fh->is_object()) {
                            double util = fh->num("utilization", 0);
                            double rem = std::clamp(100.0 - util, 0.0, 100.0);
                            time_t rst = parse_flexible_ts(*fh, "resets_at");
                            std::wstring rstTxt = rst > 0
                                ? format_reset_short(rst, ru)
                                : (hasSd && sdRem <= 0.5 ? (ru ? L"ждёт недельный" : L"awaiting weekly") : (ru ? L"не активно" : L"inactive"));
                            q.hasPrimary = true;
                            q.primaryRemainingPct = rem;
                            q.bars.push_back({ ru ? L"5 часов" : L"5 hours", rem, rstTxt });
                        }
                        if (hasSd) {
                            if (!q.hasPrimary) { q.hasPrimary = true; q.primaryRemainingPct = sdRem; }
                            else q.primaryRemainingPct = std::min(q.primaryRemainingPct, sdRem);
                            q.bars.push_back({ ru ? L"Неделя" : L"Weekly", sdRem, format_reset_short(sdRst, ru) });
                        }
                        q.status = q.hasPrimary ? status_from_remaining(q.primaryRemainingPct) : Status::Ok;
                        return q;
                    }
                }
            }
        }
    }

    q.status = Status::NeedsSetup;
    q.badge = L"";
    q.subtitle = ru ? L"Войди в аккаунт 1 раз" : L"Sign in once via Claude CLI";
    q.actionLabel = ru ? L"Войти" : L"Sign in";
    q.actionCmd = L"$env:ANTHROPIC_AUTH_TOKEN=''; $env:ANTHROPIC_BASE_URL=''; claude auth login";
    return q;
}

// ======================= ANTIGRAVITY PROVIDER =======================
inline std::wstring find_agy_cli() {
    auto home = get_user_profile();
    wchar_t localApp[MAX_PATH]{}, roamApp[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    GetEnvironmentVariableW(L"APPDATA", roamApp, MAX_PATH);

    std::vector<std::filesystem::path> candidates = {
        std::filesystem::path(localApp) / L"agy" / L"bin" / L"agy.exe",
        std::filesystem::path(home) / L".local" / L"bin" / L"agy.exe",
        std::filesystem::path(home) / L".local" / L"bin" / L"agy.cmd",
        std::filesystem::path(localApp) / L"Programs" / L"antigravity-cli" / L"agy.exe",
        std::filesystem::path(localApp) / L"antigravity-cli" / L"agy.exe",
        std::filesystem::path(localApp) / L"Antigravity" / L"bin" / L"agy.exe",
        std::filesystem::path(roamApp) / L"npm" / L"agy.cmd"
    };
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c)) return c.wstring();
    }

    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, L"agy.exe", nullptr, MAX_PATH, found, nullptr) > 0) return found;
    if (SearchPathW(nullptr, L"agy.cmd", nullptr, MAX_PATH, found, nullptr) > 0) return found;
    return L"";
}

// Runs a CLI command inside a headless Windows ConPTY pseudo-console so neither
// the process nor ANY of its console child/grandchild processes can ever flash a
// visible cmd/conhost/Windows Terminal window on screen.
inline std::string run_hidden_command(const std::wstring& cmdLine, DWORD timeoutMs = 11000) {
    HANDLE ptyInR = nullptr, ptyInW = nullptr, ptyOutR = nullptr, ptyOutW = nullptr;
    CreatePipe(&ptyInR, &ptyInW, nullptr, 0);
    CreatePipe(&ptyOutR, &ptyOutW, nullptr, 0);

    HPCON hPC = nullptr;
    COORD ptySize{ 120, 30 };
    HRESULT hrPty = CreatePseudoConsole(ptySize, ptyInR, ptyOutW, 0, &hPC);
    if (ptyInR) CloseHandle(ptyInR);
    if (ptyOutW) CloseHandle(ptyOutW);

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE outR = nullptr, outW = nullptr, inR = nullptr, inW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0)) {
        if (hPC) ClosePseudoConsole(hPC);
        if (ptyInW) CloseHandle(ptyInW);
        if (ptyOutR) CloseHandle(ptyOutR);
        return "";
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    CreatePipe(&inR, &inW, &sa, 0);
    if (inW) {
        SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
        CloseHandle(inW); // immediate EOF on stdin
    }

    STARTUPINFOEXW siEx{};
    siEx.StartupInfo.cb = sizeof(siEx);
    siEx.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    siEx.StartupInfo.hStdInput = inR;
    siEx.StartupInfo.hStdOutput = outW;
    siEx.StartupInfo.hStdError = outW;
    siEx.StartupInfo.wShowWindow = SW_HIDE;

    SIZE_T attrSize = 0;
    std::vector<BYTE> attrBuf;
    bool hasAttr = false;
    if (SUCCEEDED(hrPty) && hPC) {
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        if (attrSize > 0) {
            attrBuf.resize(attrSize);
            siEx.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)attrBuf.data();
            if (InitializeProcThreadAttributeList(siEx.lpAttributeList, 1, 0, &attrSize)) {
                if (UpdateProcThreadAttribute(siEx.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hPC, sizeof(hPC), nullptr, nullptr)) {
                    hasAttr = true;
                }
            }
        }
    }

    // Job object guarantees any leftover grandchild is reaped when we finish
    HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
    if (hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    DWORD flags = EXTENDED_STARTUPINFO_PRESENT | (hasAttr ? 0 : CREATE_NO_WINDOW);
    BOOL ok = CreateProcessW(nullptr, &mutableCmd[0], nullptr, nullptr, TRUE,
                             flags, nullptr, nullptr, &siEx.StartupInfo, &pi);

    CloseHandle(outW);
    if (inR) CloseHandle(inR);
    if (hasAttr) DeleteProcThreadAttributeList(siEx.lpAttributeList);

    if (!ok) {
        CloseHandle(outR);
        if (hJob) CloseHandle(hJob);
        if (hPC) ClosePseudoConsole(hPC);
        if (ptyInW) CloseHandle(ptyInW);
        if (ptyOutR) CloseHandle(ptyOutR);
        return "";
    }

    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);

    std::string out;
    char buf[4096];
    DWORD bytesRead = 0;
    DWORD startTick = GetTickCount();

    while (true) {
        // Drain ConPTY output pipe so child processes never block
        DWORD pAvail = 0;
        if (ptyOutR && PeekNamedPipe(ptyOutR, nullptr, 0, nullptr, &pAvail, nullptr) && pAvail > 0) {
            ReadFile(ptyOutR, buf, std::min<DWORD>(pAvail, sizeof(buf)), &bytesRead, nullptr);
        }

        DWORD avail = 0;
        if (PeekNamedPipe(outR, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            if (ReadFile(outR, buf, std::min<DWORD>(avail, sizeof(buf)), &bytesRead, nullptr) && bytesRead > 0) {
                out.append(buf, bytesRead);
                if (out.size() > 512 * 1024) break;
            }
        } else {
            if (WaitForSingleObject(pi.hProcess, 35) == WAIT_OBJECT_0) {
                while (PeekNamedPipe(outR, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                    if (!ReadFile(outR, buf, std::min<DWORD>(avail, sizeof(buf)), &bytesRead, nullptr) || bytesRead == 0) break;
                    out.append(buf, bytesRead);
                }
                break;
            }
            if (GetTickCount() - startTick > timeoutMs) {
                TerminateProcess(pi.hProcess, 1);
                break;
            }
        }
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(outR);
    if (hJob) CloseHandle(hJob);
    if (hPC) ClosePseudoConsole(hPC);
    if (ptyInW) CloseHandle(ptyInW);
    if (ptyOutR) CloseHandle(ptyOutR);
    return exitCode == 0 ? out : "";
}

inline void collect_agy_bars(const minijson::Value& v, std::vector<BarRow>& bars) {
    if (bars.size() >= 2) return;
    if (v.is_array()) {
        for (const auto& item : v.arr) collect_agy_bars(item, bars);
        return;
    }
    if (!v.is_object()) return;

    auto try_pct = [&](const std::vector<std::string>& keys, double& out) -> bool {
        for (const auto& k : keys) {
            if (v.has_num(k)) {
                double val = v.num(k);
                if (k.find("Fraction") != std::string::npos || k.find("fraction") != std::string::npos || (val > 0.0 && val <= 1.0))
                    val *= 100.0;
                out = std::clamp(val, 0.0, 100.0);
                return true;
            }
        }
        return false;
    };

    double rem = 0, used = 0;
    bool hasRem = try_pct({ "remainingPercent", "remaining_percent", "remainingFraction", "remaining_fraction" }, rem);
    bool hasUsed = !hasRem && try_pct({ "usedPercent", "used_percent", "usedFraction", "used_fraction", "utilization" }, used);

    if (hasRem || hasUsed) {
        double effRem = hasRem ? rem : std::clamp(100.0 - used, 0.0, 100.0);
        std::string lbl;
        for (const auto& k : { "label", "name", "window", "modelGroup", "model_group", "bucket" }) {
            lbl = v.str(k);
            if (!lbl.empty()) break;
        }
        if (lbl.empty()) lbl = "Квота";

        time_t rst = 0;
        for (const auto& k : { "resetsAt", "resets_at", "resetTime", "reset_time", "resetAt", "reset_at" }) {
            rst = parse_flexible_ts(v, k);
            if (rst > 0) break;
        }
        bars.push_back({ minihttp::utf8_to_wide(lbl), effRem, format_reset_short(rst) });
        return;
    }

    for (const auto& kv : v.obj) {
        if (kv.second.is_object() || kv.second.is_array())
            collect_agy_bars(kv.second, bars);
    }
}

inline AgentQuota fetch_antigravity(bool ru = true) {
    AgentQuota q;
    q.id = ProviderId::Antigravity;
    q.name = L"Antigravity";
    q.badge = L"";
    q.updatedAt = std::time(nullptr);

    auto agy = find_agy_cli();
    if (agy.empty()) {
        q.status = Status::NeedsSetup;
        q.subtitle = ru ? L"Подключи утилиту Google" : L"Install official agy CLI";
        q.actionLabel = ru ? L"Подключить" : L"Install";
        q.actionCmd = L"$p=\\\"$env:TEMP\\agy-install.ps1\\\"; Invoke-WebRequest -UseBasicParsing https://antigravity.google/cli/install.ps1 -OutFile $p; powershell -ExecutionPolicy Bypass -File $p";
        return q;
    }

    std::string raw = run_hidden_command(L"\"" + agy + L"\" usage --json", 11000);
    size_t start = raw.find('{');
    size_t arrStart = raw.find('[');
    if (arrStart != std::string::npos && (start == std::string::npos || arrStart < start)) start = arrStart;

    minijson::Value doc;
    if (start != std::string::npos && minijson::parse(raw.substr(start), doc) && doc.is_object()) {
        // Parse official agy usage --json schema: command.data.groups[].buckets[]
        const minijson::Value* groups = nullptr;
        if (auto cmd = doc.get("command"); cmd && cmd->is_object()) {
            if (auto dat = cmd->get("data"); dat && dat->is_object()) {
                groups = dat->get("groups");
            }
        }
        if (groups && groups->is_array() && !groups->arr.empty()) {
            // Pick primary Gemini group (or the group with lowest remaining quota if 3p is lower)
            const minijson::Value* chosen = &groups->arr[0];
            double bestMin = 2.0;
            for (const auto& grp : groups->arr) {
                if (!grp.is_object()) continue;
                auto bks = grp.get("buckets");
                if (!bks || !bks->is_array()) continue;
                double grpMin = 2.0;
                for (const auto& b : bks->arr) {
                    if (b.has_num("remaining_fraction")) grpMin = std::min(grpMin, b.num("remaining_fraction"));
                }
                if (grpMin < bestMin) {
                    bestMin = grpMin;
                    chosen = &grp;
                }
            }

            std::string gName = chosen->str("name");
            if (gName.find("Gemini") != std::string::npos) q.badge = L"Gemini";
            else if (gName.find("Claude") != std::string::npos) q.badge = L"3P";
            else q.badge = L"AGY";

            BarRow b5h, bWeek;
            bool has5h = false, hasWeek = false;
            if (auto bks = chosen->get("buckets"); bks && bks->is_array()) {
                for (const auto& b : bks->arr) {
                    if (!b.is_object() || !b.has_num("remaining_fraction")) continue;
                    double rem = std::clamp(b.num("remaining_fraction") * 100.0, 0.0, 100.0);
                    time_t rst = parse_flexible_ts(b, "reset_time");
                    std::string win = b.str("window");
                    if (win == "5h") {
                        b5h = { ru ? L"5 часов" : L"5 hours", rem, rst > 0 ? format_reset_short(rst, ru) : (ru ? L"не активно" : L"inactive") };
                        has5h = true;
                    } else if (win == "weekly") {
                        bWeek = { ru ? L"Неделя" : L"Weekly", rem, rst > 0 ? format_reset_short(rst, ru) : (ru ? L"не активно" : L"inactive") };
                        hasWeek = true;
                    }
                }
            }
            if (has5h) q.bars.push_back(b5h);
            if (hasWeek) q.bars.push_back(bWeek);
        }

        if (q.bars.empty()) {
            collect_agy_bars(doc, q.bars);
        }

        if (!q.bars.empty()) {
            double mn = 100.0;
            for (const auto& b : q.bars) mn = std::min(mn, b.remainingPct);
            q.hasPrimary = true;
            q.primaryRemainingPct = mn;
            q.status = status_from_remaining(mn);
            return q;
        }
    }

    q.status = Status::NeedsSetup;
    q.subtitle = ru ? L"Войди в agy CLI через Google" : L"Sign in via agy CLI";
    q.actionLabel = ru ? L"Войти" : L"Sign in";
    q.actionCmd = L"agy";
    return q;
}

} // namespace quota
