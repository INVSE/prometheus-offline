#pragma once

struct Component_50_Input;
struct Entity;

//Minimal offline match flow (TDM to N kills or a time limit): waits for the local hero, broadcasts the match-start
//game message, scores kills from the offline damage paths, shows a Tab scoreboard and a result overlay.
namespace match_flow {
	void tick(Component_50_Input* input);
	void draw(); //Call after ImGui::NewFrame()
	void note_damage(Entity* victim, int attacker_team, float before, float after);
	void request_restart();
	void start_now();
	bool is_live();
}
