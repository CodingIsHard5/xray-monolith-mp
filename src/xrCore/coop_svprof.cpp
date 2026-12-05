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
	"st_think", "st_touch", "st_inventory", "st_phys",
	// step 1d, on the COOP_SVPROF2: line
	"m_process", "m_visual", "m_sound", "m_hit", "m_misc", "m_visobj", "m_sndhitobj", "m_enemies", "m_item", "m_danger",
	"m_find", "b_lua", "t_brain", "t_move", "t_eval", "t_eval_rep", "t_lua_act", "a_alloc", "n_clsend", "n_report",
	"w_xform", "w_calc", "w_fresh", "k_calc", "n_export", "n_send", "n_lockwait", "n_import",
	"p_act_t", "p_act_b", "p_srch_t", "p_srch_b", "bw_b", "bw_o",
	"i_cal", "i_lookup", "i_en", "i_cast", "i_read", "i_read1",
	"x_cal", "x_gate", "x_en", "x_cast", "x_rel",
	"v_cal", "v_s0", "v_s1", "v_s2", "v_q_frustum", "v_q_rel", "v_u_diff", "v_t_pt", "v_t_ray", "v_t_qray", "v_t_qray_b",
	"v_t_obj", "v_t_obj_b", "v_t_tail"};
static_assert(sizeof(s_names) / sizeof(s_names[0]) == csp_count, "one name per slot");
static const int s_line2_first = csp_m_process; // slots from here on go on the second line

static const char* s_cnames[cspc_count] = {"find_calls", "find_len", "evals", "eval_rep", "thinks", "allocs",
	"w_calcs", "k_wx", "w_fresh", "exp_objs", "exp_parented", "exp_bytes", "facelog",
	"p_upd_t", "p_upd_b", "p_pass_t", "p_pass_b", "p_search_t", "p_search_b", "p_aev_t", "p_aev_b", "p_sev_t", "p_sev_b",
	"bw_calls", "bw_ubi",
	"imp_objs", "imp_sz1", "imp_samp", "imp_samp_sz1", "imp_body", "imp_noent", "imp_calls",
	"mk_ents", "mk_samp", "mk_reach", "mk_samp_reach", "mk_actor", "mk_notrel", "mk_calls",
	"v_calls", "v_samp", "v_s2", "v_samp_s2", "v_q_spatial", "v_q_seen", "v_u_new", "v_u_del", "v_items", "v_samp_items",
	"v_nocform", "v_zero", "v_near", "v_far", "v_samp_far", "v_cache", "v_tri", "v_query", "v_pre_blocked",
	"v_samp_pre_blocked", "v_qray_objs", "v_obj_tests", "v_obj_tests_b", "v_coll", "v_coll_new", "v_invis"};
static_assert(sizeof(s_cnames) / sizeof(s_cnames[0]) == cspc_count, "one name per counter");

// step 1f: the cost of one strstr(Core.Params, "-xrnet_facelog"), in picoseconds, measured three times on the game
// thread at the first report (3 x 20000 calls). Timing each real call would cost more than the call; the reading
// multiplies this by the counted calls. Measure only.
static u64 s_facelog_ps[3] = {0, 0, 0};
static void coop_facelog_bench()
{
	volatile uintptr_t sink = 0;
	for (int b = 0; b < 3; ++b)
	{
		const u64 t0 = CPU::QPC();
		for (int i = 0; i < 20000; ++i)
			sink = sink + uintptr_t(strstr(Core.Params, "-xrnet_facelog"));
		const u64 dt = CPU::QPC() - t0;
		s_facelog_ps[b] = u64(double(dt) * 1e12 / double(CPU::qpc_freq) / 20000.0);
	}
	(void)sink;
}
// step 1g: the same bench for the strstr inside xr_enet::enabled(), which the loopback import runs per object.
static u64 s_udp_ps[3] = {0, 0, 0};
static void coop_udp_bench()
{
	volatile uintptr_t sink = 0;
	for (int b = 0; b < 3; ++b)
	{
		const u64 t0 = CPU::QPC();
		for (int i = 0; i < 20000; ++i)
			sink = sink + uintptr_t(strstr(Core.Params, "-xrnet_udp"));
		const u64 dt = CPU::QPC() - t0;
		s_udp_ps[b] = u64(double(dt) * 1e12 / double(CPU::qpc_freq) / 20000.0);
	}
	(void)sink;
}
static std::atomic<u64> s_cnt[cspc_count];
XRCORE_API std::atomic<int> g_coop_svctx{0};
XRCORE_API int g_coop_eval_depth = 0;
XRCORE_API int g_coop_planner_depth = 0;
XRCORE_API int g_coop_vis = 0;
static std::vector<const void*> s_eval_seen; // game thread only

void coop_svprof_count(int counter, u64 n)
{
	if (counter >= 0 && counter < cspc_count)
		s_cnt[counter].fetch_add(n, std::memory_order_relaxed);
}

bool coop_svprof_eval_seen(const void* evaluator)
{
	for (const void* p : s_eval_seen)
		if (p == evaluator)
			return true;
	s_eval_seen.push_back(evaluator);
	return false;
}

void coop_svprof_eval_reset()
{
	s_eval_seen.clear();
}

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

bool coop_svprof_on_game_thread()
{
	return coop_on_game_thread();
}

// step 1d: Objects.Update time by class, same rules as the scheduler table (game thread only)
static std::unordered_map<const std::type_info*, coop_class_acc> s_ocls;
static std::atomic<u32> s_ocls_offthread{0};

void coop_svoclass_add(const std::type_info& ti, u64 ticks, const void* obj)
{
	if (!coop_on_game_thread())
	{
		s_ocls_offthread.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	coop_class_acc& a = s_ocls[&ti];
	a.ticks += ticks;
	a.calls += 1;
	if (obj)
		a.objs.insert(obj);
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

static void coop_svclass_report_table(std::unordered_map<const std::type_info*, coop_class_acc>& tbl, const char* head,
                                      u32 win_ms, double scale);

static void coop_svclass_report(u32 win_ms, double scale)
{
	coop_svclass_report_table(s_cls, nullptr, win_ms, scale);
	char head[160];
	xr_sprintf(head, "~ COOP_SVPROF_OCLASS: win_ms=%u", win_ms);
	coop_svclass_report_table(s_ocls, head, win_ms, scale);
}

static void coop_svclass_report_table(std::unordered_map<const std::type_info*, coop_class_acc>& tbl, const char* head,
                                      u32 win_ms, double scale)
{
	std::vector<std::pair<const std::type_info*, coop_class_acc*>> v;
	v.reserve(tbl.size());
	u64 total = 0;
	for (auto& kv : tbl)
	{
		v.emplace_back(kv.first, &kv.second);
		total += kv.second.ticks;
	}
	std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second->ticks > b.second->ticks; });
	std::string line;
	char tmp[512];
	if (!head)
		xr_sprintf(tmp, "~ COOP_SVPROF_CLASS: win_ms=%u total=%.2f classes=%u budget_breaks=%u budget_ms_mean=%.2f frames=%u offthread=%u |",
		           win_ms, double(total) * scale, u32(v.size()), s_cls_breaks, s_cls_frames ? s_cls_budget_sum / s_cls_frames : 0.0,
		           s_cls_frames, s_cls_offthread.exchange(0, std::memory_order_relaxed));
	else
		xr_sprintf(tmp, "%s total=%.2f classes=%u offthread=%u |", head, double(total) * scale, u32(v.size()),
		           s_ocls_offthread.exchange(0, std::memory_order_relaxed));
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
	tbl.clear();
	if (!head)
	{
		s_cls_breaks = 0; s_cls_frames = 0; s_cls_budget_sum = 0;
	}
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
			s_ocls.clear();
		}
		return;
	}
	const double ms_per_s_scale = 1000.0 / double(span); // ticks summed over the window -> ms per second
	string4096 line;
	int n = xr_sprintf(line, "~ COOP_SVPROF: win_ms=%u clients=%d entities=%d upd_bytes=%u |",
	                   u32(span * 1000 / CPU::qpc_freq), clients, entities, bytes_sent);
	for (int s = 0; s < s_line2_first; ++s)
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
	// step 1d: the new slots and the counters on their own line (Log: no 2048 cut), so the first line is unchanged
	{
		std::string l2;
		char tmp[160];
		xr_sprintf(tmp, "~ COOP_SVPROF2: win_ms=%u |", u32(span * 1000 / CPU::qpc_freq));
		l2 += tmp;
		for (int s = s_line2_first; s < csp_count; ++s)
		{
			const u64 g = s_acc[0][s].exchange(0, std::memory_order_relaxed);
			const u64 o = s_acc[1][s].exchange(0, std::memory_order_relaxed);
			const u32 gc = s_calls[0][s].exchange(0, std::memory_order_relaxed);
			const u32 oc = s_calls[1][s].exchange(0, std::memory_order_relaxed);
			xr_sprintf(tmp, " %s=%.2f/%u o=%.2f/%u", s_names[s], double(g) * ms_per_s_scale, gc, double(o) * ms_per_s_scale, oc);
			l2 += tmp;
		}
		if (!s_facelog_ps[0])
		{
			coop_facelog_bench();
			coop_udp_bench();
		}
		l2 += " | counts";
		for (int c = 0; c < cspc_count; ++c)
		{
			xr_sprintf(tmp, " %s=%llu", s_cnames[c], (unsigned long long)s_cnt[c].exchange(0, std::memory_order_relaxed));
			l2 += tmp;
		}
		xr_sprintf(tmp, " facelog_ps_a=%llu facelog_ps_b=%llu facelog_ps_c=%llu", (unsigned long long)s_facelog_ps[0],
		           (unsigned long long)s_facelog_ps[1], (unsigned long long)s_facelog_ps[2]);
		l2 += tmp;
		xr_sprintf(tmp, " udp_ps_a=%llu udp_ps_b=%llu udp_ps_c=%llu", (unsigned long long)s_udp_ps[0],
		           (unsigned long long)s_udp_ps[1], (unsigned long long)s_udp_ps[2]);
		l2 += tmp;
		Log(l2.c_str());
	}
	if (coop_svclass_on() && coop_on_game_thread()) // the class table is game-thread only; never touched elsewhere
		coop_svclass_report(u32(span * 1000 / CPU::qpc_freq), ms_per_s_scale);
	FlushLog();
}

// step 1j: called at the stalker's Exec_Visibility call site. Every 7th call on the game thread is timed.
int coop_vis_enter()
{
	if (coop_svprof_parse() <= 0 || !coop_on_game_thread())
		return 0;
	static u32 s_n = 0;
	return (++s_n % 7 == 0) ? 2 : 1;
}
