#include "bots.h"
#include "entity_admin.h"
#include "game.h"
#include "player_spawner.h"
#include "Statescript.h"
#include "StatescriptVar.h"
#include "stu_resources.h"
#include "STU_Editable.h"
#include "MovementState.h"
#include "Logs/Logs.h"
#include "match_flow.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace bots {
	static constexpr __int64 DEFAULT_HERO = 0x02E0000000000003; //Tracer
	static constexpr int WORLD_STATE_RUNNING = 8;
	static constexpr double RESPAWN_DELAY_SECS = 3.0;

	struct Bot {
		uint32_t controller = 0;
		uint32_t model = 0;
		uint32_t controller_global = 0;
		uint32_t model_global = 0;
		__int64 hero = 0;
		int team = 1;
		Vector4 position{};
		Vector4 rotation{ 0, 0, 0, 1 };
		Vector4 spawn_position{};
		Vector4 spawn_rotation{ 0, 0, 0, 1 };
		double respawn_at = 0;
		double next_attack = 0;
		float strafe_dir = 1.f;
		double flip_at = 0;
		double last_pose = 0;
	};
	static std::vector<Bot> s_bots{};
	static bool s_attack_enabled = true;
	static bool s_move_enabled = false;

	void set_attack_enabled(bool enabled) { s_attack_enabled = enabled; }
	bool attack_enabled() { return s_attack_enabled; }
	void set_move_enabled(bool enabled) { s_move_enabled = enabled; }
	bool move_enabled() { return s_move_enabled; }

	//Quaternion (x, y, z, w) forward vector convention: Z forward, Y up (same as server_nodes::look_rotation).
	static Vector3 quat_forward(const Vector4& q) {
		float x = q.X, y = q.Y, z = q.Z, w = q.W;
		return Vector3(2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y));
	}

	static Vector4 yaw_rotation(float yaw) {
		return Vector4(0, std::sin(yaw / 2.f), 0, std::cos(yaw / 2.f));
	}

	static bool spawn_at(Bot& bot) {
		auto hero_stu = stu_resources::GetByID(bot.hero);
		auto entity = hero_stu ? hero_stu->to_editable().get_argument_resource("m_gameplayEntity") : nullptr;
		if (!entity || !entity->has_resource()) {
			LOG_CORE(Warn, "Bots: hero {:X} data not loaded\n", bot.hero);
			return false;
		}
		player_spawner spawner(hero_spawn_entity(bot.hero, entity->resource_id));
		spawner.controller_info.heroid = bot.hero;
		spawner.model_info.heroid = bot.hero;
		spawner.controller_info.load_2f_33 = false;
		spawner.controller_info.set_localent = false;
		spawner.controller_info.team = bot.team;
		spawner.model_info.team = bot.team;
		spawner.model_info.set_position = true;
		spawner.model_info.spawn_position = bot.position;
		spawner.model_info.spawn_rotation = bot.rotation;
		auto spawned = spawner.spawn();
		if (!spawned.first || !spawned.second) {
			LOG_CORE(Warn, "Bots: failed to spawn hero {:X}\n", bot.hero);
			return false;
		}
		auto on_backref_assigned = (void(__fastcall*)(Entity*, uint*))(globals::gameBase + 0xd07830);
		on_backref_assigned(spawned.second, &spawned.first->entity_id);
		bot.controller = spawned.first->entity_id;
		bot.model = spawned.second->entity_id;
		bot.controller_global = spawned.first->entity_global_id;
		bot.model_global = spawned.second->entity_global_id;
		bot.respawn_at = 0;
		bot.next_attack = GetGameRuntimeSecs() + 1.0;
		LOG_CORE(Info, "Bots: spawned hero {:X} team {} controller {} model {} at ({:.2f}, {:.2f}, {:.2f})\n", bot.hero, bot.team,
			bot.controller, bot.model, bot.position.X, bot.position.Y, bot.position.Z);
		return true;
	}

	static void apply_bot_pose(Bot& bot, Entity* model, const Vector4& pos, const Vector4& rot, int walk_lr, int walk_fb, double now) {
		if (!model)
			return;
		if (auto c1 = model->getById<Component_1_SceneRendering>(1)) {
			c1->SetScale(Vector4(1, 1, 1, 1));
			c1->SetPosRotation(pos, rot);
			c1->SetVisible();
		}
		if (auto c15 = model->getById<Component_15_STUCharacterMoverComponent>(0x15)) {
			for (MovementState* st : { &c15->movement_state_1, &c15->movement_state_2 }) {
				st->absolute_position = pos;
				st->rotation_quaternion = rot;
				st->position_delta = Vector4(0, 0, 0, 0);
				st->gravity_delta = Vector4(0, 0, 0, 0);
				st->walk_direction = WalkDirection{ (WalkDirectionLR)walk_lr, (WalkDirectionFB)walk_fb };
				st->last_walk_direction = st->walk_direction;
			}
		}
		if (now - bot.last_pose < 0.05)
			return;
		bot.last_pose = now;
		if (auto c12 = model->getById<Component_12_STUMovementStateComponent>(0x12)) {
			c12->mov_state.absolute_position = pos;
			c12->mov_state.rotation_quaternion = rot;
			c12->mov_state.walk_direction = WalkDirection{ (WalkDirectionLR)walk_lr, (WalkDirectionFB)walk_fb };
			auto timing = GameEntityAdmin() ? GameEntityAdmin()->GameEA_timing : nullptr;
			c12->mov_state.command_frame = timing ? timing->tick_count : 1;
			auto create_rot_matrix = (void(__fastcall*)(MovementState*, Matrix4x4*))(globals::gameBase + 0x102a610);
			create_rot_matrix(&c12->mov_state, &c12->mov_state.rotation_matrix);
			c12->PasteMovementState(&c12->mov_state);
		}
	}

	bool spawn_dummy(__int64 hero_id, int team, float distance) {
		if (team < 0 || team > 3)
			return false;
		if (!GameEntityAdmin())
			return false;
		auto world = get_system27_WorldEngineSystem(GameEntityAdmin());
		if (!world || world->world_state != WORLD_STATE_RUNNING)
			return false;
		auto controller = GameEntityAdmin()->getLocalEnt();
		auto ref = controller ? controller->getById<Component_20_ModelReference>(0x20) : nullptr;
		auto hero = ref ? GameEntityAdmin()->getEntById(ref->cam_attach_entid) : nullptr;
		auto scene = hero ? hero->getById<Component_1_SceneRendering>(1) : nullptr;
		if (!hero || !scene) {
			LOG_CORE(Warn, "Bots: no local hero to spawn near\n");
			return false;
		}
		Vector4 hero_pos = scene->position;
		Vector4 hero_rot = scene->rotation;
		if (auto mover = hero->getById<Component_15_STUCharacterMoverComponent>(0x15)) {
			auto& state = mover->movement_state_2;
			float mag = std::fabs(state.absolute_position.X) + std::fabs(state.absolute_position.Y) + std::fabs(state.absolute_position.Z);
			if (mag > 0.01f)
				hero_pos = state.absolute_position;
			auto& q = state.rotation_quaternion;
			if (q.X != 0 || q.Y != 0 || q.Z != 0 || q.W != 0)
				hero_rot = q;
		}
		auto forward = quat_forward(hero_rot);
		Vector3 direction(hero->entity_id ? forward.X : 0, 0, forward.Z);
		float len = std::sqrt(direction.X * direction.X + direction.Z * direction.Z);
		if (len < 1e-4f) {
			direction = Vector3(0, 0, 1);
			len = 1;
		}
		direction.X /= len;
		direction.Z /= len;
		Bot bot{};
		bot.hero = hero_id ? hero_id : DEFAULT_HERO;
		bot.team = team;
		bot.position = Vector4(hero_pos.X + direction.X * distance, hero_pos.Y, hero_pos.Z + direction.Z * distance, 0);
		//Face the player
		Vector3 to_player(hero_pos.X - bot.position.X, 0, hero_pos.Z - bot.position.Z);
		bot.rotation = yaw_rotation(std::atan2(to_player.X, to_player.Z));
		bot.spawn_position = bot.position;
		bot.spawn_rotation = bot.rotation;
		if (!spawn_at(bot))
			return false;
		s_bots.push_back(bot);
		return true;
	}

	void clear() {
		if (!GameEntityAdmin()) {
			s_bots.clear();
			return;
		}
		auto world = get_system27_WorldEngineSystem(GameEntityAdmin());
		if (!world || world->world_state != WORLD_STATE_RUNNING) {
			s_bots.clear();
			return;
		}
		for (auto& bot : s_bots) {
			if (auto model = GameEntityAdmin()->getEntById(bot.model))
				if (model->entity_global_id == bot.model_global)
					GameEntityAdmin()->delEnt(model);
			if (auto controller = GameEntityAdmin()->getEntById(bot.controller))
				if (controller->entity_global_id == bot.controller_global)
					GameEntityAdmin()->delEnt(controller);
		}
		s_bots.clear();
	}

	int count() {
		return (int)s_bots.size();
	}

	void tick() {
		if (!GameEntityAdmin() || s_bots.empty())
			return;
		auto world = get_system27_WorldEngineSystem(GameEntityAdmin());
		if (!world)
			return;
		if (world->world_state != WORLD_STATE_RUNNING) {
			s_bots.clear(); //Map unloaded: entities are gone, do not touch old pointers/ids
			return;
		}
		double now = GetGameRuntimeSecs();
		static double s_last_tick = 0;
		float dt = s_last_tick ? (float)std::min(now - s_last_tick, 0.1) : 0.f;
		s_last_tick = now;
		Entity* local_model = nullptr;
		Component_28_STUHealthComponent* local_health = nullptr;
		if (auto local_ctrl = GameEntityAdmin()->getLocalEnt()) {
			if (auto ref = local_ctrl->getById<Component_20_ModelReference>(0x20))
				local_model = GameEntityAdmin()->getEntById(ref->cam_attach_entid);
			if (local_model)
				local_health = local_model->getById<Component_28_STUHealthComponent>(0x28);
		}
		for (auto& bot : s_bots) {
			auto model = GameEntityAdmin()->getEntById(bot.model);
			auto controller = GameEntityAdmin()->getEntById(bot.controller);
			if (model && model->entity_global_id != bot.model_global)
				model = nullptr;
			if (controller && controller->entity_global_id != bot.controller_global)
				controller = nullptr;
			auto health = model ? model->getById<Component_28_STUHealthComponent>(0x28) : nullptr;
			float hp = health ? health->CalcTotalCurrentHealth() : -1.f;
			bool dead = !model || !controller || (health && hp <= 0.01f);
			if (model && health) {
				if (auto ss = model->getById<Component_23_Statescript>(0x23); ss && ss->ss_inner.rid_entity_varbag) {
					StatescriptPrimitive hp_cv{}, max_cv{}, alive{};
					hp_cv.type = StatescriptPrimitive_FLT;
					*(float*)&hp_cv.value = hp;
					ss->ss_inner.rid_entity_varbag->SetVar({ StatescriptVar_ENTITY_VARBAG, 0x0D800000000006C4 }, hp_cv);
					max_cv.type = StatescriptPrimitive_FLT;
					*(float*)&max_cv.value = health->CalcTotalMaxHealth();
					ss->ss_inner.rid_entity_varbag->SetVar({ StatescriptVar_ENTITY_VARBAG, 0x0D800000000006C9 }, max_cv);
					alive.type = StatescriptPrimitive_BYTE;
					alive.value = hp > 0.01f ? 1 : 0;
					ss->ss_inner.rid_entity_varbag->SetVar({ StatescriptVar_ENTITY_VARBAG, 0xD8000000000094C }, alive);
				}
			}
			if (dead && !bot.respawn_at)
				bot.respawn_at = now + RESPAWN_DELAY_SECS;
			if (!dead && s_move_enabled && match_flow::is_live() && model && local_model && dt > 0.f) {
				Vector4 bot_pos = bot.position;
				if (auto c15 = model->getById<Component_15_STUCharacterMoverComponent>(0x15)) {
					auto& ap = c15->movement_state_2.absolute_position;
					if (std::fabs(ap.X) + std::fabs(ap.Y) + std::fabs(ap.Z) > 0.01f)
						bot_pos = ap;
				}
				Vector4 hero_pos{};
				if (auto c1 = local_model->getById<Component_1_SceneRendering>(1))
					hero_pos = c1->position;
				float dx = hero_pos.X - bot_pos.X, dz = hero_pos.Z - bot_pos.Z;
				float dist = std::sqrt(dx * dx + dz * dz);
				float nx = dist > 1e-4f ? dx / dist : 0.f, nz = dist > 1e-4f ? dz / dist : 1.f;
				float speed = 3.0f, mx = 0.f, mz = 0.f;
				int walk_lr = 0, walk_fb = 0;
				if (dist > 7.f) {
					mx = nx * speed * dt;
					mz = nz * speed * dt;
					walk_fb = 0x7F;
				}
				else if (dist > 3.f) {
					if (now >= bot.flip_at) {
						bot.strafe_dir = -bot.strafe_dir;
						bot.flip_at = now + 1.8 + (rand() % 100) / 100.f;
					}
					mx = nz * bot.strafe_dir * speed * 0.6f * dt;
					mz = -nx * bot.strafe_dir * speed * 0.6f * dt;
					walk_lr = bot.strafe_dir > 0 ? 0x7F : 0x81;
				}
				else {
					mx = -nx * speed * 0.7f * dt;
					mz = -nz * speed * 0.7f * dt;
					walk_fb = 0x81;
				}
				Vector4 next = bot_pos;
				next.X += mx;
				next.Z += mz;
				float sx = next.X - bot.spawn_position.X, sz = next.Z - bot.spawn_position.Z;
				float sdist = std::sqrt(sx * sx + sz * sz);
				if (sdist > 18.f) {
					next.X = bot.spawn_position.X + sx / sdist * 18.f;
					next.Z = bot.spawn_position.Z + sz / sdist * 18.f;
				}
				next.Y = bot.spawn_position.Y;
				bot.position = next;
				float face = std::atan2(hero_pos.X - next.X, hero_pos.Z - next.Z);
				bot.rotation = yaw_rotation(face);
				apply_bot_pose(bot, model, bot.position, bot.rotation, walk_lr, walk_fb, now);
			}
			if (!dead && s_attack_enabled && match_flow::is_live() && bot.team != 0 && local_model && local_health &&
				local_health->CalcTotalCurrentHealth() > 0.f && now >= bot.next_attack) {
				Vector4 bot_pos{};
				if (auto c1 = model ? model->getById<Component_1_SceneRendering>(1) : nullptr)
					bot_pos = c1->position;
				Vector4 hero_pos{};
				if (auto c1 = local_model->getById<Component_1_SceneRendering>(1))
					hero_pos = c1->position;
				float dx = hero_pos.X - bot_pos.X, dy = hero_pos.Y - bot_pos.Y, dz = hero_pos.Z - bot_pos.Z;
				float dist2 = dx * dx + dy * dy + dz * dz;
				if (dist2 <= 25.f * 25.f) {
					float before = local_health->CalcTotalCurrentHealth();
					float hp_now = apply_damage_to_health(local_health, 6.f);
					match_flow::note_damage(local_model, bot.team, before, hp_now);
					bot.next_attack = now + 1.5;
					LOG_CORE(Info, "[BOT_HIT] bot {} hit local hero for 6 -> HP {:.0f} (dist {:.1f}m)\n", bot.model, hp_now, std::sqrt(dist2));
				}
			}
			if (bot.respawn_at && now >= bot.respawn_at) {
				if (auto old_model = GameEntityAdmin()->getEntById(bot.model))
					if (old_model->entity_global_id == bot.model_global)
						GameEntityAdmin()->delEnt(old_model);
				if (auto old_controller = GameEntityAdmin()->getEntById(bot.controller))
					if (old_controller->entity_global_id == bot.controller_global)
						GameEntityAdmin()->delEnt(old_controller);
				bot.controller = bot.model = bot.controller_global = bot.model_global = 0;
				bot.respawn_at = 0;
				bot.position = bot.spawn_position;
				bot.rotation = bot.spawn_rotation;
				bot.flip_at = 0;
				bot.last_pose = 0;
				if (!spawn_at(bot))
					bot.respawn_at = now + RESPAWN_DELAY_SECS;
			}
		}
	}
}
