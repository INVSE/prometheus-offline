#include "bots.h"
#include "entity_admin.h"
#include "game.h"
#include "player_spawner.h"
#include "Statescript.h"
#include "stu_resources.h"
#include "STU_Editable.h"
#include "Logs/Logs.h"
#include <cmath>
#include <vector>

namespace bots {
	static constexpr __int64 DEFAULT_HERO = 0x02E0000000000003; //Tracer
	static constexpr int WORLD_STATE_RUNNING = 8;
	static constexpr double RESPAWN_DELAY_SECS = 3.0;

	struct Bot {
		uint32_t controller = 0;
		uint32_t model = 0;
		__int64 hero = 0;
		int team = 1;
		Vector4 position{};
		Vector4 rotation{ 0, 0, 0, 1 };
		double respawn_at = 0;
	};
	static std::vector<Bot> s_bots{};

	//Quaternion (x, y, z, w) forward vector convention: Z forward, Y up (same as server_nodes::look_rotation).
	static Vector3 quat_forward(const Vector4& q) {
		float x = q.X, y = q.Y, z = q.Z, w = q.W;
		return Vector3(2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y));
	}

	static Vector4 yaw_rotation(float yaw) {
		return Vector4(0, std::sin(yaw / 2.f), 0, std::cos(yaw / 2.f));
	}

	static void place_model(Entity* model, const Vector4& position, const Vector4& rotation) {
		if (!model)
			return;
		if (auto scene = model->getById<Component_1_SceneRendering>(1)) {
			scene->SetPosRotation(position, rotation);
			scene->SetScale(Vector4(1, 1, 1, 1));
		}
		if (auto mover = model->getById<__int64>(0x15))
			*((Vector4*)((__int64)mover + 0xC70)) = position;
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
		auto spawned = spawner.spawn();
		if (!spawned.first || !spawned.second) {
			LOG_CORE(Warn, "Bots: failed to spawn hero {:X}\n", bot.hero);
			return false;
		}
		place_model(spawned.second, bot.position, bot.rotation);
		bot.controller = spawned.first->entity_id;
		bot.model = spawned.second->entity_id;
		bot.respawn_at = 0;
		LOG_CORE(Info, "Bots: spawned hero {:X} team {} controller {} model {} at ({:.2f}, {:.2f}, {:.2f})\n", bot.hero, bot.team,
			bot.controller, bot.model, bot.position.X, bot.position.Y, bot.position.Z);
		return true;
	}

	bool spawn_dummy(__int64 hero_id, int team, float distance) {
		if (!GameEntityAdmin())
			return false;
		auto world = get_system27_WorldEngineSystem(GameEntityAdmin());
		if (!world || world->world_state != WORLD_STATE_RUNNING)
			return false;
		auto controller = GameEntityAdmin()->getLocalEnt();
		auto ref = controller ? controller->getById<Component_20_ModelReference>(0x20) : nullptr;
		auto hero = ref ? GameEntityAdmin()->getEntById(ref->cam_attach_entid) : nullptr;
		auto scene = hero ? hero->getById<Component_1_SceneRendering>(1) : nullptr;
		if (!scene) {
			LOG_CORE(Warn, "Bots: no local hero to spawn near\n");
			return false;
		}
		auto forward = quat_forward(scene->rotation);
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
		bot.position = Vector4(scene->position.X + direction.X * distance, scene->position.Y, scene->position.Z + direction.Z * distance, 0);
		//Face the player
		Vector3 to_player(scene->position.X - bot.position.X, 0, scene->position.Z - bot.position.Z);
		bot.rotation = yaw_rotation(std::atan2(to_player.X, to_player.Z));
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
				GameEntityAdmin()->delEnt(model);
			if (auto controller = GameEntityAdmin()->getEntById(bot.controller))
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
		for (auto& bot : s_bots) {
			auto model = GameEntityAdmin()->getEntById(bot.model);
			auto controller = GameEntityAdmin()->getEntById(bot.controller);
			auto health = model ? model->getById<Component_28_STUHealthComponent>(0x28) : nullptr;
			bool dead = !model || !controller || (health && health->vfptr->GetFullCurrentHealth(health) <= 0.01f);
			if (dead && !bot.respawn_at)
				bot.respawn_at = now + RESPAWN_DELAY_SECS;
			if (bot.respawn_at && now >= bot.respawn_at) {
				if (auto old_model = GameEntityAdmin()->getEntById(bot.model))
					GameEntityAdmin()->delEnt(old_model);
				if (auto old_controller = GameEntityAdmin()->getEntById(bot.controller))
					GameEntityAdmin()->delEnt(old_controller);
				bot.controller = bot.model = 0;
				bot.respawn_at = 0;
				if (!spawn_at(bot))
					bot.respawn_at = now + RESPAWN_DELAY_SECS;
			}
		}
	}
}
