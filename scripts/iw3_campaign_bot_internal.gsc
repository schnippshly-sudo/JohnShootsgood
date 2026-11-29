// Campaign-safe integration of the IW3 Bot Warfare _bot_internal lifecycle.
// The per-bot state layout and reset fields follow upstream IW3 Bot Warfare;
// competitive UAV, killcam and gameplay loops are intentionally not started.

added()
{
	self endon( "disconnect" );
	self.pers[ "bots" ] = [];
	self.pers[ "bots" ][ "skill" ] = [];
	// Upstream IW3 Bot Warfare skill 4: competent, visible reaction delay,
	// and enough aim error to keep the campaign companion imperfect.
	self.pers[ "bots" ][ "skill" ][ "base" ] = 4;
	self.pers[ "bots" ][ "skill" ][ "aim_time" ] = 0.3;
	self.pers[ "bots" ][ "skill" ][ "init_react_time" ] = 600;
	self.pers[ "bots" ][ "skill" ][ "reaction_time" ] = 400;
	self.pers[ "bots" ][ "skill" ][ "no_trace_ads_time" ] = 1000;
	self.pers[ "bots" ][ "skill" ][ "no_trace_look_time" ] = 1500;
	self.pers[ "bots" ][ "skill" ][ "remember_time" ] = 3000;
	self.pers[ "bots" ][ "skill" ][ "fov" ] = 0.55;
	self.pers[ "bots" ][ "skill" ][ "dist_max" ] = 5000;
	self.pers[ "bots" ][ "skill" ][ "dist_start" ] = 3350;
	self.pers[ "bots" ][ "skill" ][ "spawn_time" ] = 0.35;
	self.pers[ "bots" ][ "skill" ][ "help_dist" ] = 1000;
	self.pers[ "bots" ][ "skill" ][ "semi_time" ] = 0.5;
	self.pers[ "bots" ][ "skill" ][ "shoot_after_time" ] = 0.5;
	self.pers[ "bots" ][ "skill" ][ "aim_offset_time" ] = 0.5;
	self.pers[ "bots" ][ "skill" ][ "aim_offset_amount" ] = 2;
	self.pers[ "bots" ][ "skill" ][ "bone_update_interval" ] = 0.75;
	self.pers[ "bots" ][ "skill" ][ "bones" ] = "j_spineupper,j_spineupper,j_ankle_le,j_ankle_ri,j_head,j_head";
	self.pers[ "bots" ][ "skill" ][ "ads_fov_multi" ] = 0.5;
	self.pers[ "bots" ][ "skill" ][ "ads_aimspeed_multi" ] = 0.5;

	self.pers[ "bots" ][ "behavior" ] = [];
	self.pers[ "bots" ][ "behavior" ][ "strafe" ] = 30;
	self.pers[ "bots" ][ "behavior" ][ "nade" ] = 25;
	self.pers[ "bots" ][ "behavior" ][ "sprint" ] = 55;
	self.pers[ "bots" ][ "behavior" ][ "camp" ] = 5;
	self.pers[ "bots" ][ "behavior" ][ "follow" ] = 5;
	self.pers[ "bots" ][ "behavior" ][ "crouch" ] = 10;
	self.pers[ "bots" ][ "behavior" ][ "switch" ] = 1;
	self.pers[ "bots" ][ "behavior" ][ "class" ] = 1;
	self.pers[ "bots" ][ "behavior" ][ "jump" ] = 35;
	self.pers[ "bots" ][ "behavior" ][ "quickscope" ] = false;
	self.pers[ "bots" ][ "behavior" ][ "initswitch" ] = 10;
}

connected()
{
	self endon( "disconnect" );
	self.bot = spawnstruct();
	self resetBotVars();
}

resetBotVars()
{
	self.bot.script_target = undefined;
	self.bot.script_target_offset = undefined;
	self.bot.target = undefined;
	self.bot.targets = [];
	self.bot.target_this_frame = undefined;
	self.bot.after_target = undefined;
	self.bot.after_target_pos = undefined;
	self.bot.moveto = self.origin;
	self.bot.script_aimpos = undefined;
	self.bot.script_goal = undefined;
	self.bot.script_goal_dist = 0.0;
	self.bot.next_wp = -1;
	self.bot.second_next_wp = -1;
	self.bot.towards_goal = undefined;
	self.bot.astar = [];
	self.bot.stop_move = false;
	self.bot.greedy_path = false;
	self.bot.wantsprint = false;
	self.bot.climbing = false;
	self.bot.last_next_wp = -1;
	self.bot.last_second_next_wp = -1;
	self.bot.isfrozen = false;
	self.bot.sprintendtime = -1;
	self.bot.isreloading = false;
	self.bot.issprinting = false;
	self.bot.isfragging = false;
	self.bot.issmoking = false;
	self.bot.isfraggingafter = false;
	self.bot.issmokingafter = false;
	self.bot.isknifing = false;
	self.bot.isknifingafter = false;
	self.bot.knifing_target = undefined;
	self.bot.semi_time = false;
	self.bot.jump_time = undefined;
	self.bot.last_fire_time = -1;
	self.bot.is_cur_full_auto = false;
	self.bot.cur_weap_dist_multi = 1;
	self.bot.is_cur_sniper = false;
	self.bot.prio_objective = false;
	self.bot.rand = randomint( 100 );
	self botstop();
}

disconnected()
{
	self.bot = undefined;
	self.pers[ "bots" ] = undefined;
}
