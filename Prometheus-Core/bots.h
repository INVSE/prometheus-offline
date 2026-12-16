#pragma once

//Offline enemy/friendly hero dummies: spawned as non-local hero entities (controller + model) on a team, placed
//explicitly in the world. First step towards real bots: no AI or damage yet; health comes from player_spawner.
namespace bots {
	//Spawns an enemy dummy in front of the local hero; hero_id 0 = Tracer. Returns false when hero data is not loaded.
	bool spawn_dummy(__int64 hero_id = 0, int team = 1, float distance = 4.0f);
	void clear();
	int count();
	void tick();
	void set_attack_enabled(bool enabled);
	bool attack_enabled();
	void set_move_enabled(bool enabled);
	bool move_enabled();
}
