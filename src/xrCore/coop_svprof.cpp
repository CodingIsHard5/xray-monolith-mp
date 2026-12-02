#include "stdafx.h"
#include "coop_svprof.h"
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>

// See coop_svprof.h. Accumulators are atomics: a scope can close on the game thread or on another one.

XRCORE_API int g_coop_svprof = -1;

static std::atomic<u64> s_acc[2][csp_count];    // [0] game thread, [1] any other thread
static std::atomic<u32> s_calls[2][csp_count];
static std::atomic<DWORD> s_game_tid{0};
static u64 s_window_start = 0;
static u32 s_lines = 0;

static const char* s_names[csp_count] = {
	"frame", "framemove", "wait_mt", "seqpar_main", "ds_sleep", "mt_cycle", "net_update", "sv_update", "sv_game",
	"sv_sendgame", "sv_make", "sv_sendupd", "sv_relevance", "sv_flush", "cl_receive", "game_events", "objects",
	"scheduler", "script_level", "physics", "st_total", "st_pre", "st_squad", "st_vision", "st_memory", "st_base",
	"st_think", "st_touch", "st_inventory", "st_phys"};

int coop_svprof_parse()
{
	if (g_coop_svprof < 0)
		g_coop_svprof = strstr(Core.Params, "-coop_svprof") ? 1 : 0;
	return g_coop_svprof;
}

void coop_svprof_set_game_thread()
{
	if (coop_svprof_parse() <= 0)
		return;
	s_game_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
}

void coop_svprof_add(int slot, u64 ticks)
{
	if (slot < 0 || slot >= csp_count)
		return;
	const int other = (GetCurrentThreadId() == s_game_tid.load(std::memory_order_relaxed)) ? 0 : 1;
	s_acc[other][slot].fetch_add(ticks, std::memory_order_relaxed);
	s_calls[other][slot].fetch_add(1, std::memory_order_relaxed);
}


// ---- step 1b: scheduler time by class (game thread only, so plain containers) ----
XRCORE_API int g_coop_svclass = -1;
struct coop_class_acc
{
	u64 ticks = 0;
	u32 calls = 0;
	std::unordered_set<const void*> objs;
};
static std::unordered_map<const std::type_info*, coop_class_acc> s_cls;
static std::atomic<u32> s_cls_offthread{0};
static u32 s_cls_breaks = 0, s_cls_frames = 0;
static double s_cls_budget_sum = 0;

int coop_svclass_parse()
{
	if (g_coop_svclass < 0)
		g_coop_svclass = (strstr(Core.Params, "-coop_svclass") && coop_svprof_parse() > 0) ? 1 : 0;
	return g_coop_svclass;
}

static bool coop_on_game_thread()
{
	return GetCurrentThreadId() == s_game_tid.load(std::memory_order_relaxed);
}

void coop_svclass_add(const std::type_info& ti, u64 ticks, const void* obj)
{
	if (!coop_on_game_thread())
	{
		s_cls_offthread.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	coop_class_acc& a = s_cls[&ti];
	a.ticks += ticks;
	a.calls += 1;
	if (obj)
		a.objs.insert(obj);
}

void coop_svclass_budget_break()
{
	if (coop_on_game_thread())
		++s_cls_breaks;
}

void coop_svclass_frame(float budget_ms)
{
	if (!coop_on_game_thread())
		return;
	++s_cls_frames;
	s_cls_budget_sum += budget_ms;
}

static void coop_svclass_clean_name(const char* raw, char* out, size_t cap)
{
	if (!strncmp(raw, "class ", 6)) raw += 6;
	else if (!strncmp(raw, "struct ", 7)) raw += 7;
	size_t i = 0;
	for (; raw[i] && i + 1 < cap; ++i)
		out[i] = (raw[i] == ' ' || raw[i] == '=' || raw[i] == '/' || raw[i] == '|') ? '_' : raw[i];
	out[i] = 0;
}

static void coop_svclass_report(u32 win_ms, double scale)
{
	std::vector<std::pair<const std::type_info*, coop_class_acc*>> v;
	v.reserve(s_cls.size());
	u64 total = 0;
	for (auto& kv : s_cls)
	{
		v.emplace_back(kv.first, &kv.second);
		total += kv.second.ticks;
	}
	std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second->ticks > b.second->ticks; });
	std::string line;
	char tmp[512];
	xr_sprintf(tmp, "~ COOP_SVPROF_CLASS: win_ms=%u total=%.2f classes=%u budget_breaks=%u budget_ms_mean=%.2f frames=%u offthread=%u |",
	           win_ms, double(total) * scale, u32(v.size()), s_cls_breaks, s_cls_frames ? s_cls_budget_sum / s_cls_frames : 0.0,
	           s_cls_frames, s_cls_offthread.exchange(0, std::memory_order_relaxed));
	line += tmp;
	u64 rt = 0; u32 rc = 0; u32 ro = 0;
	for (size_t i = 0; i < v.size(); ++i)
	{
		if (i < 40)
		{
			char nm[200];
			coop_svclass_clean_name(v[i].first->name(), nm, sizeof(nm));
			xr_sprintf(tmp, " %s=%.3f/%u/%u", nm, double(v[i].second->ticks) * scale, v[i].second->calls, u32(v[i].second->objs.size()));
			line += tmp;
		}
		else
		{
			rt += v[i].second->ticks; rc += v[i].second->calls; ro += u32(v[i].second->objs.size());
		}
	}
	if (v.size() > 40)
	{
		xr_sprintf(tmp, " _rest=%.3f/%u/%u", double(rt) * scale, rc, ro);
		line += tmp;
	}
	s_cls.clear();
	s_cls_breaks = 0; s_cls_frames = 0; s_cls_budget_sum = 0;
	Log(line.c_str()); // Log, not Msg: Msg cuts lines at 2048 characters
}

void coop_svprof_report(int clients, int entities, u32 bytes_sent)
{
	if (coop_svprof_parse() <= 0)
		return;
	const u64 now = CPU::QPC();
	if (!s_window_start)
	{
		s_window_start = now;
		return;
	}
	const u64 span = now - s_window_start;
	if (span < 5 * CPU::qpc_freq)
		return;
	s_window_start = now;
	if (++s_lines > 4000) // about 5.5 hours of lines; then silent
	{
		if (g_coop_svclass > 0 && coop_on_game_thread())
		{
			g_coop_svclass = 0; // stop the class split too, and free what it holds
			s_cls.clear();
		}
		return;
	}
	const double ms_per_s_scale = 1000.0 / double(span); // ticks summed over the window -> ms per second
	string4096 line;
	int n = xr_sprintf(line, "~ COOP_SVPROF: win_ms=%u clients=%d entities=%d upd_bytes=%u |",
	                   u32(span * 1000 / CPU::qpc_freq), clients, entities, bytes_sent);
	for (int s = 0; s < csp_count; ++s)
	{
		const u64 g = s_acc[0][s].exchange(0, std::memory_order_relaxed);
		const u64 o = s_acc[1][s].exchange(0, std::memory_order_relaxed);
		const u32 gc = s_calls[0][s].exchange(0, std::memory_order_relaxed);
		const u32 oc = s_calls[1][s].exchange(0, std::memory_order_relaxed);
		if (n > 0 && n < int(sizeof(line)) - 96)
			n += xr_sprintf(line + n, sizeof(line) - n, " %s=%.2f/%u o=%.2f/%u", s_names[s], double(g) * ms_per_s_scale, gc,
			                double(o) * ms_per_s_scale, oc);
	}
	Msg("%s", line);
	if (coop_svclass_on() && coop_on_game_thread()) // the class table is game-thread only; never touched elsewhere
		coop_svclass_report(u32(span * 1000 / CPU::qpc_freq), ms_per_s_scale);
	FlushLog();
}
