#include "match_flow.h"
#include "entity_admin.h"
#include "game.h"
#include "quick_play.h"
#include "server_nodes.h"
#include "Logs/Logs.h"
#include <imgui.h>
#include <cstdlib>
#include <format>
#include <atomic>
#include <string>

namespace match_flow {
	static constexpr int WORLD_STATE_RUNNING = 8;
	static constexpr int LOGICAL_BUTTON_SCOREBOARD = 168;
	static constexpr __int64 MATCH_START_MESSAGE = 0x240000000000071;

	enum class Phase { Idle, Waiting, Live, Ended };
	static Phase s_phase = Phase::Idle;
	static bool s_world_running = false;
	static bool s_started = false;
	static bool s_doors_checked = false;
	static bool s_scoreboard_held = false;
	static std::atomic<bool> s_restart_pending{ false };
	static int s_kills[2]{};
	static int s_deaths[2]{};
	static double s_started_at = 0;
	static double s_live_at = 0;
	static double s_hero_seen_at = -1;
	static __int64 s_map = 0;

	static int env_int(const char* name, int fallback) {
		auto value = getenv(name);
		if (!value || !*value)
			return fallback;
		try {
			int parsed = std::stoi(value);
			return parsed > 0 ? parsed : fallback;
		}
		catch (...) {
			return fallback;
		}
	}
	static int kill_limit() { return env_int("PROMETHEUS_MATCH_KILLS", 20); }
	static double time_limit() { return (double)env_int("PROMETHEUS_MATCH_SECS", 180); }

	static void reset_state() {
		s_phase = Phase::Idle;
		s_world_running = false;
		s_map = 0;
		s_started = false;
		s_doors_checked = false;
		s_restart_pending.store(false);
		s_kills[0] = s_kills[1] = s_deaths[0] = s_deaths[1] = 0;
		s_started_at = s_live_at = 0;
		s_hero_seen_at = -1;
	}

	static Entity* local_controller() {
		auto ea = GameEntityAdmin();
		return ea ? ea->getLocalEnt() : nullptr;
	}

	static Entity* local_model() {
		auto ctrl = local_controller();
		auto ref = ctrl ? ctrl->getById<Component_20_ModelReference>(0x20) : nullptr;
		return ref ? GameEntityAdmin()->getEntById(ref->cam_attach_entid) : nullptr;
	}

	static int model_team(Entity* model) {
		if (!model)
			return -1;
		if (model == local_model())
			return 0;
		auto c10 = model->getById<Component_10_FilterBits>(0x10);
		if (!c10)
			return -1;
		uint64_t bits = c10->pre_filter_bits & 0x3C0000ULL;
		for (int i = 0; i < 4; i++)
			if (bits == (0x40000ULL << i))
				return i;
		bits = c10->filter_bits & 0x3C0000ULL;
		for (int i = 0; i < 4; i++)
			if (bits == (0x40000ULL << i))
				return i;
		return -1;
	}

	bool is_live() {
		return s_phase == Phase::Live;
	}

	static void end_match() {
		if (s_phase != Phase::Live)
			return;
		s_phase = Phase::Ended;
		LOG_CORE(Info, "[MATCH] ended: team0 {} - team1 {}\n", s_kills[0], s_kills[1]);
	}

	void start_now() {
		if (s_started)
			return;
		auto world = GameEntityAdmin() ? get_system27_WorldEngineSystem(GameEntityAdmin()) : nullptr;
		if (!world || world->world_state != WORLD_STATE_RUNNING || !local_model())
			return;
		int delivered = server_nodes::broadcast_game_message(MATCH_START_MESSAGE);
		s_started = true;
		s_phase = Phase::Live;
		s_started_at = s_live_at = GetGameRuntimeSecs();
		LOG_CORE(Info, "[MATCH] live: start message delivered to {} entries (first to {} kills / {:.0f}s)\n", delivered, kill_limit(), time_limit());
	}

	void tick(Component_50_Input* input) {
		if (s_restart_pending.exchange(false)) {
			auto ea = GameEntityAdmin();
			auto world = ea ? get_system27_WorldEngineSystem(ea) : nullptr;
			auto ctrl = ea ? ea->getLocalEnt() : nullptr;
			auto info = ctrl ? ctrl->getById<Component_3F_PlayerInfo>(0x3F) : nullptr;
			__int64 hero = info && info->selected_heroid ? info->selected_heroid : quick_play::selected_hero();
			__int64 map = world && world->wanted_map_id ? world->wanted_map_id : quick_play::selected_map();
			if (hero)
				quick_play::select_hero(hero);
			reset_state();
			if (hero && map && ea && ea->getLocalEnt())
				quick_play::switch_map(map);
			return;
		}
		if (input) {
			char* buttons = input->tick10 ? input->stru1.tick0 : input->stru1.tick1;
			s_scoreboard_held = buttons && buttons[LOGICAL_BUTTON_SCOREBOARD] != 0;
		}
		else {
			s_scoreboard_held = false;
		}
		auto ea = GameEntityAdmin();
		auto world = ea ? get_system27_WorldEngineSystem(ea) : nullptr;
		bool running = world && world->world_state == WORLD_STATE_RUNNING;
		if (!running) {
			if (s_world_running || s_phase != Phase::Idle) {
				reset_state();
				s_map = 0;
			}
			s_world_running = false;
			return;
		}
		if (!s_world_running || (s_map && world->wanted_map_id && s_map != world->wanted_map_id)) {
			reset_state();
			s_world_running = true;
			s_map = world->wanted_map_id;
			s_phase = Phase::Waiting;
		}
		double now = GetGameRuntimeSecs();
		if (s_phase == Phase::Waiting) {
			if (local_model()) {
				if (s_hero_seen_at < 0)
					s_hero_seen_at = now;
				if (now - s_hero_seen_at >= 0.5)
					start_now();
			}
			else {
				s_hero_seen_at = -1;
			}
		}
		if (!s_doors_checked && s_hero_seen_at >= 0 && now - s_hero_seen_at >= 1.5) {
			int n = open_spawn_doors();
			if (n)
				LOG_CORE(Warn, "[MATCH] fallback removed {} spawn doors\n", n);
			s_doors_checked = true;
		}
		if (s_phase == Phase::Live && now - s_live_at >= time_limit())
			end_match();
	}

	void note_damage(Entity* victim, int attacker_team, float before, float after) {
		if (s_phase != Phase::Live || !victim || attacker_team < 0 || attacker_team > 1)
			return;
		if (before <= 0.01f || after > 0.01f)
			return;
		int victim_team = model_team(victim);
		if (victim_team < 0 || victim_team > 1 || victim_team == attacker_team)
			return;
		++s_kills[attacker_team];
		++s_deaths[victim_team];
		LOG_CORE(Info, "[SCORE] team {} kill -> {}-{}\n", attacker_team, s_kills[0], s_kills[1]);
		if (s_kills[attacker_team] >= kill_limit())
			end_match();
	}

	void request_restart() {
		s_restart_pending.store(true);
	}

	void draw() {
		if (s_phase == Phase::Ended && ImGui::IsKeyPressed(ImGuiKey_F8, false))
			request_restart();
		if (s_scoreboard_held && (s_phase == Phase::Live || s_phase == Phase::Ended)) {
			ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.15f), ImGuiCond_Always, ImVec2(0.5f, 0.f));
			if (ImGui::Begin("Scoreboard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
				ImGui::Text("TEAM 0: %d   |   TEAM 1: %d", s_kills[0], s_kills[1]);
				ImGui::Text("deaths: %d / %d   first to %d", s_deaths[0], s_deaths[1], kill_limit());
				if (s_phase == Phase::Live) {
					double left = time_limit() - (GetGameRuntimeSecs() - s_live_at);
					if (left < 0)
						left = 0;
					ImGui::Text("time left: %.0fs", left);
				}
			}
			ImGui::End();
		}
		if (s_phase == Phase::Ended) {
			const char* result = s_kills[0] > s_kills[1] ? "VICTORY" : (s_kills[0] < s_kills[1] ? "DEFEAT" : "DRAW");
			ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.4f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
			if (ImGui::Begin("Match result", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
				ImGui::Text("%s", result);
				ImGui::Text("Team 0 %d  -  %d Team 1", s_kills[0], s_kills[1]);
				ImGui::TextDisabled("F8: rematch (or Play menu > Restart match)");
			}
			ImGui::End();
		}
	}
}
