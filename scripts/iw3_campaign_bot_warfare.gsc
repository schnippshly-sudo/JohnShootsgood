// Campaign compatibility entry point for upstream IW3 Bot Warfare 2.3.0.
// Campaign player creation, appearance, starting inventory and native
// movement/action bridge stay owned by this adapter. Upstream lifecycle, state,
// utilities and behavior modules are loaded from maps/mp/bots/.
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

init()
{
	if ( !isdefined( level.iw3CampaignBotWarfare ) )
	{
		level.iw3CampaignBotWarfare = spawnstruct();
		level.iw3CampaignBotWarfare.bots = [];
		level.iw3CampaignBotWarfare.requested = 0;
		level.iw3CampaignBotWarfare.managerRunning = false;
	}

	level.bot_builtins = [];
	level.bot_builtins[ "printconsole" ] = ::native_printconsole;
	level.bot_builtins[ "fileexists" ] = ::native_fileexists;
	level.bot_builtins[ "botaction" ] = ::native_botaction;
	level.bot_builtins[ "botmovement" ] = ::native_botmovement;
	level.bot_builtins[ "botstop" ] = ::native_botstop;
	level.bot_builtins[ "botmoveto" ] = ::native_botmoveto;
	level.bot_builtins[ "botmeleeparams" ] = ::native_botmeleeparams;
	level.bot_builtins[ "botangles" ] = ::native_botangles;
	level.bot_builtins[ "isbot" ] = ::native_isbot;
	level.bot_builtins[ "fs_fopen" ] = ::native_fs_fopen;
	level.bot_builtins[ "fs_fclose" ] = ::native_fs_fclose;
	level.bot_builtins[ "fs_readline" ] = ::native_fs_readline;

	if ( level.script == "blackout" )
		precache_blackout_character_pool();
	else if ( level.script == "killhouse" )
		precache_killhouse_character_pool();
	else if ( level.script == "bog_b" )
		precache_bog_b_usmc_character_pool();
	else
	{
		precachemodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
		precachemodel( "viewmodel_base_viewhands" );
	}
	if ( getdvar( "iw3_campaign_bot_skill" ) == "" )
		setdvar( "iw3_campaign_bot_skill", 4 );
	maps\mp\bots\_bot::campaign_init();
	if ( level.script == "blackout" )
		level thread assign_blackout_campaign_characters();
	else if ( level.script == "killhouse" )
		level thread assign_killhouse_campaign_characters();
	else if ( level.script == "bog_b" )
		level thread assign_bog_b_usmc_campaign_characters();
	else
		level thread apply_primary_player_model();
	if ( level.script == "blackout" )
		level thread log_blackout_human_starting_inventory();
	if ( !isdefined( level.iw3CampaignCoopSurvivalStarted ) )
	{
		level.iw3CampaignCoopSurvivalStarted = true;
		level thread campaign_coop_survival_manager();
	}
	if ( !isdefined( level.iw3CampaignBotWarfare.managerRunning ) || !level.iw3CampaignBotWarfare.managerRunning )
	{
		level.iw3CampaignBotWarfare.managerRunning = true;
		level thread manage_bot_count();
	}
	if ( level.script == "bog_b" && !isdefined( level.iw3CampaignBotWarfare.playerBotModeMonitor ) )
	{
		level.iw3CampaignBotWarfare.playerBotModeMonitor = true;
		level thread campaign_player_bot_mode_monitor();
	}
	println( "IW3 Bot Warfare campaign compatibility ready; companion autonomy is controlled by iw3_campaign_bot_warfare_autonomy." );
}

// Bot Mode owns commands for the existing local campaign player. It does not
// allocate a test client or alter the player's identity, inventory, or model.
campaign_player_bot_mode_monitor()
{
	level endon( "game_ended" );
	playerControllers = [];
	for ( slot = 0; slot < 4; slot++ )
	{
		playerControllers[ slot ] = spawnstruct();
		playerControllers[ slot ].entity = undefined;
	}
	for ( ;; )
	{
		if ( getdvarint( "iw3_campaign_bot_snapshot_request" ) )
		{
			setdvar( "iw3_campaign_bot_snapshot_request", 0 );
			campaign_print_warpig_mission_snapshot();
		}
		players = maps\_load::iw3_campaign_get_participants();
	if ( isdefined( level.player ) )
	{
		foundPrimary = false;
		for ( i = 0; i < players.size; i++ )
		{
			if ( isdefined( players[ i ] ) && players[ i ] == level.player )
				foundPrimary = true;
		}
		if ( !foundPrimary )
			players[ players.size ] = level.player;
	}
	for ( slot = 0; slot < 4; slot++ )
	{
		participant = undefined;
		for ( i = 0; i < players.size; i++ )
		{
			if ( isdefined( players[ i ] ) && players[ i ] getentitynumber() == slot )
				participant = players[ i ];
		}
		playerController = playerControllers[ slot ].entity;
		if ( !isdefined( participant ) || !isalive( participant ) )
		{
			playerControllers[ slot ].entity = undefined;
			continue;
		}
		if ( participant campaignbotmode() )
		{
			if ( !isdefined( playerController ) || playerController != participant )
			{
				playerController = participant;
				playerControllers[ slot ].entity = playerController;
				playerController thread campaign_player_bot_mode_controller();
			}
		}
		else if ( isdefined( playerController ) )
		{
			playerController notify( "campaign_bot_mode_off" );
			playerController botstop();
			playerController.bot.target = undefined;
			playerController.bot.campaign_route = [];
			playerController.bot.campaign_route_index = 0;
			playerController maps\mp\bots\_bot_internal::fire( false );
			playerControllers[ slot ].entity = undefined;
		}
	}
		wait 0.1;
	}
}

campaign_print_warpig_mission_snapshot()
{
	if ( !isdefined( level.player ) )
		return;
	println( "Campaign script snapshot: map=" + level.script
		+ " loadoutComplete=" + isdefined( level.loadoutComplete )
		+ " botControlCanMove=" + level.player campaignbotcanmove()
		+ " scriptWeapon=" + level.player getcurrentweapon()
		+ " botMode=" + level.player campaignbotmode() + "." );
	if ( level.script != "bog_b" || !isdefined( level.flag ) )
		return;
	flags = [];
	flags[ flags.size ] = "aa_bog_b_zone_bog";
	flags[ flags.size ] = "aa_bog_b_zone_streets";
	flags[ flags.size ] = "truck_crush_player_in_position";
	flags[ flags.size ] = "truck_crush_tank_in_position";
	flags[ flags.size ] = "tank_clear_to_shoot";
	flags[ flags.size ] = "tank_zone_1";
	flags[ flags.size ] = "tank_zone_2";
	flags[ flags.size ] = "aa_bog_b_zone_alley";
	flags[ flags.size ] = "alley_cleared";
	flags[ flags.size ] = "player_passed_dumpster";
	flags[ flags.size ] = "start_dumpster_push";
	flags[ flags.size ] = "dumpster_pushed";
	flags[ flags.size ] = "price_at_spotter";
	flags[ flags.size ] = "ok_to_do_spotting";
	flags[ flags.size ] = "abrams_move_shoot_t72";
	flags[ flags.size ] = "tank_in_final_position";
	flags[ flags.size ] = "tank_turret_aimed_at_t72";
	flags[ flags.size ] = "t72_in_final_position";
	flags[ flags.size ] = "t72_exploded";
	flags[ flags.size ] = "friendly_reactions_over";
	flags[ flags.size ] = "abrams_advance_to_end_level";
	flags[ flags.size ] = "seaknight_dialog_done";
	println( "War Pig mission snapshot: player=" + level.player.origin );
	println( "War Pig player control: sessionstate=" + level.player.sessionstate
		+ " scriptWeapon=" + level.player getcurrentweapon()
		+ " clip=" + level.player getweaponammoclip( level.player getcurrentweapon() )
		+ " stock=" + level.player getweaponammostock( level.player getcurrentweapon() )
		+ " isbot=" + level.player isbot() );
	if ( isdefined( level.price ) )
		println( "War Pig Price snapshot: classname=" + level.price.classname
			+ " entity=" + level.price getentitynumber()
			+ " origin=" + level.price.origin + " health=" + level.price.health );
	if ( isdefined( level.price ) )
		level.player campaignactorstate( level.price );
	else
		println( "War Pig Price snapshot: entity=not_spawned" );
	if ( isdefined( level.alleyFriends ) )
	{
		for ( i = 0; i < level.alleyFriends.size; i++ )
		{
			friend = level.alleyFriends[ i ];
			if ( !isdefined( friend ) )
				continue;
			println( "War Pig alley ally snapshot: classname=" + friend.classname
				+ " entity=" + friend getentitynumber()
				+ " origin=" + friend.origin + " health=" + friend.health );
			level.player campaignactorstate( friend );
		}
	}
	if ( isdefined( level.player.bot ) && isdefined( level.player.bot.campaign_route ) )
	{
		routeSize = level.player.bot.campaign_route.size;
		routeIndex = level.player.bot.campaign_route_index;
		routeWaypoint = "none";
		if ( routeIndex < routeSize )
			routeWaypoint = level.player.bot.campaign_route[ routeIndex ];
		println( "War Pig bot route snapshot: index=" + routeIndex
			+ " size=" + routeSize + " waypoint=" + routeWaypoint );
	}
	for ( i = 0; i < flags.size; i++ )
	{
		value = "uninitialized";
		if ( isdefined( level.flag[ flags[ i ] ] ) )
			value = level.flag[ flags[ i ] ];
		println( "War Pig flag snapshot: " + flags[ i ] + "=" + value );
	}
	if ( isdefined( level.abrams ) )
	{
		currentNode = "none";
		currentGate = "uninitialized";
		if ( isdefined( level.abrams.currentNode ) )
		{
			currentNode = level.abrams.currentNode.targetname;
			if ( !isdefined( currentNode ) )
				currentNode = level.abrams.currentNode.script_noteworthy;
			if ( !isdefined( currentNode ) )
				currentNode = "unnamed";
			if ( isdefined( level.abrams.currentNode.gateopen ) )
				currentGate = level.abrams.currentNode.gateopen;
			else
				currentGate = "not_gated";
		}
		gateNode = getVehicleNode( "auto34", "targetname" );
		gateOpen = "uninitialized";
		if ( isdefined( gateNode ) && isdefined( gateNode.gateopen ) )
			gateOpen = gateNode.gateopen;
		else if ( isdefined( gateNode ) )
			gateOpen = "not_gated";
		gateOneNode = getVehicleNode( "auto70", "targetname" );
		gateOneOpen = "uninitialized";
		if ( isdefined( gateOneNode ) && isdefined( gateOneNode.gateopen ) )
			gateOneOpen = gateOneNode.gateopen;
		else if ( isdefined( gateOneNode ) )
			gateOneOpen = "not_gated";
		gateTwoNode = getVehicleNode( "auto73", "targetname" );
		gateTwoOpen = "uninitialized";
		if ( isdefined( gateTwoNode ) && isdefined( gateTwoNode.gateopen ) )
			gateTwoOpen = gateTwoNode.gateopen;
		else if ( isdefined( gateTwoNode ) )
			gateTwoOpen = "not_gated";
		println( "War Pig Abrams snapshot: origin=" + level.abrams.origin
			+ " speed=" + level.abrams getspeedmph()
			+ " currentNode=" + currentNode + " currentNodeGate=" + currentGate
			+ " auto34Gate=" + gateOpen + " auto70Gate=" + gateOneOpen
			+ " auto73Gate=" + gateTwoOpen );
	}
}

// First authored objective adapter: resolve the actual truck-crush trigger at
// runtime, project its anchor to ground with engine collision, then travel on
// the live allied path graph. Trigger contact and the mission flag decide
// completion; the compiled anchor alone never does.
campaign_player_bot_mode_controller()
{
	self endon( "disconnect" );
	self endon( "death" );
	self endon( "campaign_bot_mode_off" );
	level endon( "game_ended" );
	// A human client does not pass Bot Warfare's added()/connected() path.
	// Initialize its skill/behavior profile and the complete native bot state
	// explicitly while preserving its campaign identity, loadout, and entity.
	if ( !self isbot() )
	{
		self.bot = spawnstruct();
		self maps\mp\bots\_bot_internal::added();
		self maps\mp\bots\_bot_internal::resetBotVars();
	}
	else if ( !isdefined( self.bot ) )
	{
		self.bot = spawnstruct();
	}
	self.bot.nativeInput = true;
	self.bot.campaign_route = [];
	self.bot.campaign_route_index = 0;
	self.pers[ "bots" ][ "skill" ][ "dist_max" ] = 1800;
	self.pers[ "bots" ][ "skill" ][ "base" ] = getdvarint( "iw3_campaign_bot_skill" );
	data = spawnstruct();
	data.wasmantling = false;
	data.i = 0;
	nextRouteTime = 0;
	lastRouteReportTime = -5000;
	lastRouteReportTarget = "";
	recoveryUntil = 0;
	recoveryGoal = undefined;
	recoveryCount = 0;
	currentTargetName = undefined;
	progressWaypointIndex = -1;
	progressWaypointGoal = undefined;
	progressWaypointDistance = 999999;
	progressTime = gettime();
	println( "Campaign Bot Mode controller attached to existing player slot " + self getentitynumber() + " at " + self.origin + "." );

	for ( ;; )
	{
		if ( !self campaignbotmode() || !isalive( self ) )
		{
			self botstop();
			self maps\mp\bots\_bot_internal::fire( false );
			wait 0.05;
			continue;
		}
		if ( !self campaignbotcanmove() )
		{
			self botmovement( 0, 0 );
			self maps\mp\bots\_bot_internal::fire( false );
			wait 0.1;
			continue;
		}
		self campaign_companion_combat_tick();

		targetName = self campaign_warpig_next_target();
		if ( !isdefined( targetName ) )
		{
			if ( isdefined( currentTargetName ) )
			{
				currentTargetName = undefined;
				recoveryUntil = 0;
				recoveryGoal = undefined;
				recoveryCount = 0;
				progressWaypointIndex = -1;
				progressWaypointGoal = undefined;
				progressWaypointDistance = 999999;
				nextRouteTime = 0;
			}
		}
		else if ( !isdefined( currentTargetName ) || currentTargetName != targetName )
		{
			currentTargetName = targetName;
			// A path is valid only for the objective that produced it. Retaining
			// the prior trigger route here can leave the bot circling an already
			// consumed target after the shared campaign stage advances.
			self.bot.campaign_route = [];
			self.bot.campaign_route_index = 0;
			self.bot.campaignTruckDestination = undefined;
			recoveryUntil = 0;
			recoveryGoal = undefined;
			recoveryCount = 0;
			progressWaypointIndex = -1;
			progressWaypointGoal = undefined;
			progressWaypointDistance = 999999;
			nextRouteTime = 0;
		}
		if ( recoveryUntil > 0 && gettime() >= recoveryUntil )
		{
			recoveryUntil = 0;
			recoveryGoal = undefined;
		}
		if ( !isdefined( targetName ) || targetName == "" )
		{
			self.bot.campaign_route = [];
			self.bot.campaign_route_index = 0;
			// Let authored actors finish their normal route while this controller
			// waits for an NPC-owned mission transition. A player standing in a
			// narrow doorway can otherwise block the actor whose trigger advances
			// the campaign, even though the player has correctly consumed its own
			// trigger.
			yieldGoal = self campaignactoravoidance();
			if ( isdefined( yieldGoal ) )
			{
				self maps\mp\bots\_bot_internal::botSetMoveTo( yieldGoal );
				self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
			}
			else
				self botmovement( 0, 0 );
			if ( !isdefined( self.bot.campaignWaitReportedAt ) || gettime() - self.bot.campaignWaitReportedAt >= 5000 )
			{
				self.bot.campaignWaitReportedAt = gettime();
				println( "Campaign Bot Mode waiting for authored War Pig stage transition at " + self.origin
					+ " yieldingToActor=" + isdefined( yieldGoal ) + "." );
			}
			wait 0.25;
			continue;
		}
		triggerField = "script_noteworthy";
		if ( targetName == "player_passed_dumpster" || targetName == "door_block_trigger"
			|| targetName == "player_in_seaknight" )
			triggerField = "targetname";
		trigger = undefined;
		if ( targetName == "vehicle_gate0" )
		{
			triggers = getentarray( "trigger_multiple", "classname" );
			for ( i = 0; i < triggers.size; i++ )
			{
				if ( distance( triggers[ i ].origin, ( 4917, 978, 64 ) ) < 1 )
				{
					trigger = triggers[ i ];
					break;
				}
			}
		}
		else if ( targetName == "vehicle_gate1" )
		{
			triggers = getentarray( "trigger_multiple", "classname" );
			for ( i = 0; i < triggers.size; i++ )
			{
				if ( distance( triggers[ i ].origin, ( 3323, 1297, 64 ) ) < 1 )
				{
					trigger = triggers[ i ];
					break;
				}
			}
		}
		else if ( targetName == "vehicle_gate2" )
		{
			triggers = getentarray( "trigger_multiple", "classname" );
			for ( i = 0; i < triggers.size; i++ )
			{
				if ( distance( triggers[ i ].origin, ( 3082, 751, 64 ) ) < 1 )
				{
					trigger = triggers[ i ];
					break;
				}
			}
		}
		else
			trigger = getent( targetName, triggerField );
		if ( !isdefined( trigger ) )
		{
			self botmovement( 0, 0 );
			self.bot.campaign_route = [];
			self.bot.campaign_route_index = 0;
			if ( !isdefined( self.bot.campaignMissingTargetReported ) || self.bot.campaignMissingTargetReported != targetName )
			{
				self.bot.campaignMissingTargetReported = targetName;
				println( "Campaign Bot Mode cannot resolve authored War Pig target " + targetName + " by " + triggerField + "." );
			}
			wait 0.5;
			continue;
		}
		needsRoute = !isdefined( self.bot.campaign_route ) || self.bot.campaign_route.size == 0
			|| self.bot.campaign_route_index >= self.bot.campaign_route.size;
		if ( needsRoute && gettime() >= nextRouteTime && recoveryUntil <= 0 )
		{
			anchor = trigger.origin;
			destination = undefined;
			if ( targetName == "teams_split_up" || targetName == "start_dumpster_sequence"
				|| targetName == "player_passed_dumpster" || targetName == "door_block_trigger"
				|| targetName == "player_in_seaknight" )
			{
				// These authored brushes can straddle multiple floors or have an
				// origin whose vertical trace lands outside the playable approach.
				// Resolve the participant's same-floor brush approach first; a failed
				// trace at the raw entity origin must not suppress this route.
				destination = self campaigntriggerapproach( trigger );
			}
			else
			{
				ground = bullettrace( anchor + ( 0, 0, 128 ), anchor - ( 0, 0, 256 ), false, self );
				if ( ground[ "fraction" ] < 1 && ground[ "normal" ][ 2 ] >= 0.65 )
					destination = ground[ "position" ];
			}
			if ( isdefined( destination ) )
			{
				self.bot.campaign_route = self campaignpathfind( destination, trigger );
				self.bot.campaign_route_index = 0;
				self.bot.campaignTruckDestination = destination;
				if ( targetName != lastRouteReportTarget || gettime() - lastRouteReportTime >= 5000 )
				{
					lastRouteReportTarget = targetName;
					lastRouteReportTime = gettime();
					println( "Campaign Bot Mode route: target=" + targetName + " trigger=" + anchor + " destination=" + destination + " points=" + self.bot.campaign_route.size + "." );
				}
			}
			else
			{
				self.bot.campaign_route = [];
				println( "Campaign Bot Mode rejected target " + targetName + " anchor without walkable ground: " + anchor + "." );
			}
			nextRouteTime = gettime() + 1500;
		}

		if ( recoveryUntil > gettime() && isdefined( recoveryGoal ) )
		{
			self maps\mp\bots\_bot_internal::botSetMoveTo( recoveryGoal );
			self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
			data.i += 0.05;
		}
		else if ( isdefined( self.bot.campaign_route ) && self.bot.campaign_route.size > 0 )
		{
			// Follow closely spaced authored path nodes through alley geometry.
			// A broad 42-unit radius skipped nodes on the tight route to
			// door_block_trigger and sent the bot diagonally through the vehicle
			// approach; the engine movement stop radius is only 7 units.
			arrivalRadius = 8;
			while ( self.bot.campaign_route_index < self.bot.campaign_route.size
				&& distance( self.origin, self.bot.campaign_route[ self.bot.campaign_route_index ] ) < arrivalRadius )
				self.bot.campaign_route_index++;
			if ( targetName == "start_dumpster_sequence"
				&& isdefined( self.bot.campaignTruckDestination )
				&& distance( self.origin, self.bot.campaignTruckDestination ) <= 48 )
			{
				self.bot.campaignDumpsterSequenceStarted = true;
				self botmovement( 0, 0 );
			}
			if ( self.bot.campaign_route_index < self.bot.campaign_route.size )
			{
				goal = self.bot.campaign_route[ self.bot.campaign_route_index ];
				waypointDistance = distance( self.origin, goal );
				if ( progressWaypointIndex != self.bot.campaign_route_index
					|| !isdefined( progressWaypointGoal )
					|| distance( progressWaypointGoal, goal ) > 1 )
				{
					progressWaypointIndex = self.bot.campaign_route_index;
					progressWaypointGoal = goal;
					progressWaypointDistance = waypointDistance;
					progressTime = gettime();
					recoveryCount = 0;
				}
				yieldGoal = self campaignparticipantavoidance( goal );
				if ( isdefined( yieldGoal ) )
					goal = yieldGoal;
				self maps\mp\bots\_bot_internal::botSetMoveTo( goal );
				self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
				data.i += 0.05;
				waypointDistance = distance( self.origin, progressWaypointGoal );
				if ( waypointDistance + 12 < progressWaypointDistance )
				{
					progressWaypointDistance = waypointDistance;
					progressTime = gettime();
					recoveryCount = 0;
				}
				else if ( gettime() - progressTime > 3500 )
				{
					stalledIndex = self.bot.campaign_route_index;
					stalledCount = self.bot.campaign_route.size;
					stalledGoal = goal;
					recoveryCount++;
					recoveryGoal = self maps\mp\bots\_bot_internal::getRandomLargestStafe( 1 );
					recoveryUntil = gettime() + 800;
					self thread maps\mp\bots\_bot_internal::doMantle();
					if ( recoveryCount >= 2 && isdefined( self.bot.campaignTruckDestination ) )
					{
						replannedRoute = self campaignpathfind( self.bot.campaignTruckDestination, trigger );
						if ( isdefined( replannedRoute ) && replannedRoute.size > 0 )
						{
							self.bot.campaign_route = replannedRoute;
							self.bot.campaign_route_index = 0;
							progressWaypointIndex = -1;
							progressWaypointGoal = undefined;
							progressWaypointDistance = 999999;
							progressTime = gettime();
							println( "Campaign Bot Mode replanned target=" + targetName + " after repeated waypoint stalls at " + self.origin
								+ " destination=" + self.bot.campaignTruckDestination + " points=" + replannedRoute.size + "." );
						}
					}
					// Keep a route through its first blocked waypoint while one
					// collision-aware sidestep runs. Replan from the bot's actual position
					// only after repeated failure to reduce distance to that waypoint.
					progressTime = gettime();
					if ( isdefined( progressWaypointGoal ) )
						progressWaypointDistance = distance( self.origin, progressWaypointGoal );
					println( "Campaign Bot Mode obstacle recovery: target=" + targetName + " stalledWaypoint=" + stalledIndex
						+ "/" + stalledCount + " goal=" + stalledGoal + " attempt=" + recoveryCount + " strafeGoal=" + recoveryGoal
						+ " at=" + self.origin + "; mantle and re-plan after recovery." );
				}
			}
			else
				self botmovement( 0, 0 );
		}
		else
			self botmovement( 0, 0 );
		wait 0.05;
	}
}

// Map-specific stage adapter. It follows authored player triggers in order,
// but waits while NPCs or vehicles own the next scripted transition.
campaign_warpig_next_target()
{
	// Abrams' entry path pauses at three authored nodes until the human crosses
	// script_gatetrigger 0, 1, and 2. Route through those map triggers in path
	// order instead of taking a shorter graph route around any closed gate.
	gateNode = getVehicleNode( "auto34", "targetname" );
	if ( isdefined( gateNode ) && isdefined( gateNode.gateopen ) && !gateNode.gateopen )
		return "vehicle_gate0";
	gateNode = getVehicleNode( "auto70", "targetname" );
	if ( isdefined( gateNode ) && isdefined( gateNode.gateopen ) && !gateNode.gateopen )
		return "vehicle_gate1";
	gateNode = getVehicleNode( "auto73", "targetname" );
	if ( isdefined( gateNode ) && isdefined( gateNode.gateopen ) && !gateNode.gateopen )
		return "vehicle_gate2";

	if ( !isdefined( level.flag[ "truck_crush_player_in_position" ] )
		|| !level.flag[ "truck_crush_player_in_position" ] )
		return "truck_crush_player_in_position";

	// The authored teams-split trigger clears the streets flag after Price
	// enters his own house trigger. Check the alley flag first so that this
	// valid handoff advances the bot instead of waiting on the old streets flag.
	if ( ( !isdefined( level.flag[ "aa_bog_b_zone_alley" ] ) || !level.flag[ "aa_bog_b_zone_alley" ] )
		&& ( !isdefined( level.flag[ "alley_cleared" ] ) || !level.flag[ "alley_cleared" ] ) )
	{
		// The retail crush sequence owns the handoff to the streets stage.
		if ( !isdefined( level.flag[ "aa_bog_b_zone_streets" ] ) || !level.flag[ "aa_bog_b_zone_streets" ] )
			return undefined;
		// trigger_off() moves the consumed trigger down by 10,000 units. Once
		// the authored teams_split_up brush has fired, wait for Price's scripted
		// entry into price_inside_split_up_house instead of routing back to the
		// now-disabled trigger while the mission's own actor handoff runs.
		teamsTrigger = getent( "teams_split_up", "script_noteworthy" );
		if ( !isdefined( teamsTrigger ) || isdefined( teamsTrigger.trigger_off )
			|| teamsTrigger.origin[ 2 ] < -1000 )
			return undefined;
		return "teams_split_up";
	}

	// Pass the dumpster to release its scripted push sequence through the
	// mission's own alternative condition.
	if ( !isdefined( level.flag[ "dumpster_pushed" ] ) || !level.flag[ "dumpster_pushed" ] )
	{
		// The sequence trigger is shared by all local participants. If another
		// autonomous player has consumed it, advance this bot's local state too
		// instead of routing to the trigger_off brush below the map.
		dumpsterTrigger = getent( "start_dumpster_sequence", "script_noteworthy" );
		if ( !isdefined( dumpsterTrigger ) || isdefined( dumpsterTrigger.trigger_off )
			|| dumpsterTrigger.origin[ 2 ] < -1000 )
			self.bot.campaignDumpsterSequenceStarted = true;
		if ( !isdefined( self.bot.campaignDumpsterSequenceStarted )
			|| !self.bot.campaignDumpsterSequenceStarted )
			return "start_dumpster_sequence";
		if ( !isdefined( level.flag[ "player_passed_dumpster" ] ) || !level.flag[ "player_passed_dumpster" ] )
			return "player_passed_dumpster";
		return undefined;
	}

	// The authored door trigger releases Price's spotter and the Abrams/T-72 sequence.
	if ( !isdefined( level.flag[ "ok_to_do_spotting" ] ) || !level.flag[ "ok_to_do_spotting" ] )
		return "door_block_trigger";

	// Vehicles, dialogue, reactions and helicopter arrival are scripted waits.
	if ( !isdefined( level.flag[ "t72_exploded" ] ) || !level.flag[ "t72_exploded" ]
		|| !isdefined( level.flag[ "friendly_reactions_over" ] ) || !level.flag[ "friendly_reactions_over" ]
		|| !isdefined( level.flag[ "abrams_advance_to_end_level" ] ) || !level.flag[ "abrams_advance_to_end_level" ]
		|| !isdefined( level.flag[ "seaknight_dialog_done" ] ) || !level.flag[ "seaknight_dialog_done" ] )
		return undefined;

	return "player_in_seaknight";
}

bog_b_usmc_character_pool()
{
	characters = [];
	if ( !getdvarint( "iw3_bog_b_usmc_roster_assets_loaded" ) )
	{
		if ( !getdvarint( "iw3_bog_b_usmc_zach_available" ) )
			return characters;

		character = spawnstruct();
		character.id = "zach";
		character.body = "body_complete_sp_usmc_zach_as_mp_hitbox";
		character.head = "";
		character.hands = "viewmodel_base_viewhands";
		characters[ characters.size ] = character;
		return characters;
	}

	character = spawnstruct();
	character.id = "zach";
	character.body = "body_complete_sp_usmc_zach_as_mp_hitbox";
	character.head = "";
	character.hands = "viewmodel_base_viewhands";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "james";
	character.body = "jsg_bog_b_usmc_james_body";
	character.head = "jsg_bog_b_usmc_james_head";
	character.hands = "viewmodel_base_viewhands";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "ryan";
	character.body = "jsg_bog_b_usmc_ryan_body";
	character.head = "jsg_bog_b_usmc_ryan_head";
	character.hands = "viewmodel_base_viewhands";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sami";
	character.body = "jsg_bog_b_usmc_james_body";
	character.head = "jsg_bog_b_usmc_sami_head";
	character.hands = "viewmodel_base_viewhands";
	characters[ characters.size ] = character;
	return characters;
}

precache_bog_b_usmc_character_pool()
{
	characters = bog_b_usmc_character_pool();
	for ( i = 0; i < characters.size; i++ )
	{
		precachemodel( characters[ i ].body );
		if ( characters[ i ].head != "" )
			precachemodel( characters[ i ].head );
	}
	precachemodel( "viewmodel_base_viewhands" );
}

// Select distinct entries using the same indexed-without-replacement routine
// in production assignment and the deterministic in-engine roster test.
select_bog_b_usmc_characters( available, selectionCount, rolls, fallbackPool )
{
	selected = [];
	remaining = [];
	for ( i = 0; i < available.size; i++ )
		remaining[ remaining.size ] = available[ i ];
	for ( i = 0; i < selectionCount && remaining.size > 0; i++ )
	{
		roll = rolls[ i % rolls.size ];
		pick = roll % remaining.size;
		selected[ selected.size ] = remaining[ pick ];
		next = [];
		for ( j = 0; j < remaining.size; j++ )
		{
			if ( j != pick )
				next[ next.size ] = remaining[ j ];
		}
		remaining = next;
	}
	for ( i = selected.size; i < selectionCount; i++ )
	{
		if ( fallbackPool.size == 0 )
			break;
		roll = rolls[ i % rolls.size ];
		selected[ selected.size ] = fallbackPool[ roll % fallbackPool.size ];
	}
	return selected;
}

apply_bog_b_usmc_campaign_character( player, character )
{
	// Fast restarts and the explicit model test hook can apply a second roster
	// entry to the same entity. Remove only previously attached roster heads so
	// DObj assembly never keeps multiple 51-bone head skeletons attached.
	for ( attachIndex = player getattachsize() - 1; attachIndex >= 0; attachIndex-- )
	{
		attachedModel = player getattachmodelname( attachIndex );
		if ( attachedModel == "jsg_bog_b_usmc_james_head"
			|| attachedModel == "jsg_bog_b_usmc_ryan_head"
			|| attachedModel == "jsg_bog_b_usmc_sami_head" )
		{
			attachedTag = player getattachtagname( attachIndex );
			player detach( attachedModel, attachedTag );
		}
	}
	player setmodel( character.body );
	if ( character.head != "" )
		player attach( character.head, "", true );
	player setviewmodel( character.hands );
	player.pers[ "iw3BogBCharacterId" ] = character.id;
	println( "Bog B USMC character assignment: slot " + player getentitynumber() + " id " + character.id
		+ " body " + character.body + " head " + character.head + " hands " + character.hands + "." );
}

assign_bog_b_usmc_campaign_characters()
{
	level endon( "game_ended" );
	testRan = false;
	for ( ;; )
	{
		if ( !testRan && getdvarint( "iw3_campaign_character_roster_test" ) )
		{
			run_bog_b_usmc_roster_tests();
			testRan = true;
		}
		if ( isdefined( level.loadoutComplete ) && isdefined( level.player ) )
		{
			players = maps\_load::iw3_campaign_get_participants();
			active = [];
			usedIds = [];
			if ( isdefined( players ) )
			{
				for ( i = 0; i < players.size; i++ )
				{
					player = players[ i ];
					if ( !isdefined( player ) )
						continue;
					slot = player getentitynumber();
					if ( slot < 0 || slot > 3 )
						continue;
					if ( slot == 0 )
					{
						if ( player isbot() )
							continue;
					}
					else if ( !player isbot() || !isdefined( player.pers[ "isBotWarfare" ] ) || !player.pers[ "isBotWarfare" ]
						|| !isdefined( player.pers[ "iw3BogBStartingInventoryComplete" ] )
						|| !player.pers[ "iw3BogBStartingInventoryComplete" ] )
						continue;
					active[ active.size ] = player;
					if ( isdefined( player.pers[ "iw3BogBCharacterId" ] ) )
						usedIds[ usedIds.size ] = player.pers[ "iw3BogBCharacterId" ];
				}
			}
			pending = [];
			for ( i = 0; i < active.size; i++ )
			{
				player = active[ i ];
				if ( !isdefined( player.pers[ "iw3BogBCharacterId" ] ) )
					pending[ pending.size ] = player;
			}
			if ( pending.size > 0 || getdvar( "iw3_bog_b_usmc_test_character" ) != "" )
			{
				pool = bog_b_usmc_character_pool();
				if ( pool.size == 0 )
				{
					if ( !isdefined( level.iw3BogBNoVerifiedCharacterLogged ) )
					{
						println( "Bog B USMC roster assignment blocked: no complete converted Marine set or verified Zach fallback is available." );
						level.iw3BogBNoVerifiedCharacterLogged = true;
					}
				}
				else
				{
					testCharacterId = getdvar( "iw3_bog_b_usmc_test_character" );
					testCharacter = undefined;
					if ( testCharacterId != "" )
					{
						for ( i = 0; i < pool.size; i++ )
						{
							if ( pool[ i ].id == testCharacterId )
								testCharacter = pool[ i ];
						}
					}
					if ( isdefined( testCharacter ) )
					{
						for ( i = 0; i < active.size; i++ )
						{
							player = active[ i ];
							if ( !isdefined( player.pers[ "iw3BogBTestCharacterId" ] )
								|| player.pers[ "iw3BogBTestCharacterId" ] != testCharacterId )
							{
								apply_bog_b_usmc_campaign_character( player, testCharacter );
								player.pers[ "iw3BogBTestCharacterId" ] = testCharacterId;
							}
						}
						pending = [];
					}
					else if ( testCharacterId != "" && !isdefined( level.iw3BogBBadCharacterTestIdLogged ) )
					{
						println( "Bog B USMC character test request ignored; the requested id is not in the verified roster." );
						level.iw3BogBBadCharacterTestIdLogged = true;
					}
				}
				if ( pending.size == 0 )
					wait 0.25;
				else
				{
				available = [];
				for ( i = 0; i < pool.size; i++ )
				{
					inUse = false;
					for ( j = 0; j < usedIds.size; j++ )
					{
						if ( usedIds[ j ] == pool[ i ].id )
							inUse = true;
					}
					if ( !inUse )
						available[ available.size ] = pool[ i ];
				}
				rolls = [];
				for ( i = 0; i < pending.size; i++ )
					rolls[ rolls.size ] = randomint( 65536 );
				choices = select_bog_b_usmc_characters( available, pending.size, rolls, pool );
				for ( i = 0; i < choices.size; i++ )
				{
					player = pending[ i ];
					character = choices[ i ];
					apply_bog_b_usmc_campaign_character( player, character );
				}
				}
			}
		}
		wait 0.25;
	}
}

run_bog_b_usmc_roster_tests()
{
	pool = bog_b_usmc_character_pool();
	failures = 0;
	for ( seed = 0; seed < 3; seed++ )
	{
		rolls = [];
		for ( i = 0; i < pool.size + 2; i++ )
			rolls[ i ] = ( seed * 7919 + i * 104729 + 37 ) % 65536;
		for ( count = 1; count <= pool.size + 2; count++ )
		{
			selected = select_bog_b_usmc_characters( pool, count, rolls, pool );
			if ( selected.size != count )
			{
				failures++;
				println( "Bog B USMC roster test FAIL: seed " + seed + " participant count " + count + " selected " + selected.size );
			}
			for ( i = 0; i < selected.size; i++ )
			{
				for ( j = i + 1; j < selected.size; j++ )
				{
					if ( selected[ i ].id == selected[ j ].id )
					{
						if ( i < pool.size && j < pool.size )
						{
							failures++;
							println( "Bog B USMC roster test FAIL: duplicate before roster exhaustion " + selected[ i ].id + " seed " + seed + " count " + count );
						}
					}
				}
			}
		}
	}
	if ( failures == 0 )
		println( "Bog B USMC roster test PASS: three deterministic roll sets, participant counts 1 through 6, unique picks until pool exhaustion and fallback thereafter." );
	else
		println( "Bog B USMC roster test FAIL: " + failures + " failures." );
}

blackout_character_pool()
{
	characters = [];
	character = spawnstruct();
	character.id = "sas_hugh";
	character.faction = "sas";
	character.body = "jsg_blackout_sas_hugh_body";
	character.head = "jsg_blackout_sas_hugh_head";
	character.hands = "viewhands_sas_woodland";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_mac";
	character.faction = "sas";
	character.body = "jsg_blackout_sas_mac_body";
	character.head = "jsg_blackout_sas_mac_head";
	character.hands = "viewhands_sas_woodland";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_peter";
	character.faction = "sas";
	character.body = "jsg_blackout_sas_peter_body";
	character.head = "jsg_blackout_sas_peter_head";
	character.hands = "viewhands_sas_woodland";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_todd";
	character.faction = "sas";
	character.body = "jsg_blackout_sas_todd_body";
	character.head = "jsg_blackout_sas_todd_head";
	character.hands = "viewhands_sas_woodland";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_zied";
	character.faction = "sas";
	character.body = "jsg_blackout_sas_zied_body";
	character.head = "jsg_blackout_sas_zied_head";
	character.hands = "viewhands_sas_woodland";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "russian_loyalist_a";
	character.faction = "loyalist";
	character.body = "jsg_blackout_russian_loyalist_a_body";
	character.head = "jsg_blackout_russian_loyalist_a_head";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "russian_loyalist_b";
	character.faction = "loyalist";
	character.body = "jsg_blackout_russian_loyalist_b_body";
	character.head = "jsg_blackout_russian_loyalist_b_head";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "russian_loyalist_c";
	character.faction = "loyalist";
	character.body = "jsg_blackout_russian_loyalist_c_body";
	character.head = "jsg_blackout_russian_loyalist_c_head";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;
	return characters;
}

precache_blackout_character_pool()
{
	characters = blackout_character_pool();
	for ( i = 0; i < characters.size; i++ )
	{
		precachemodel( characters[ i ].body );
		precachemodel( characters[ i ].head );
	}
	precachemodel( "viewhands_sas_woodland" );
	precachemodel( "viewhands_black_kit" );
}

killhouse_character_pool()
{
	characters = [];
	character = spawnstruct();
	character.id = "sas_urban_assault";
	character.body = "body_mp_sas_urban_assault";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_urban_recon";
	character.body = "body_mp_sas_urban_recon";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_urban_sniper";
	character.body = "body_mp_sas_urban_sniper";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_urban_specops";
	character.body = "body_mp_sas_urban_specops";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;

	character = spawnstruct();
	character.id = "sas_urban_support";
	character.body = "body_mp_sas_urban_support";
	character.hands = "viewhands_black_kit";
	characters[ characters.size ] = character;
	return characters;
}

precache_killhouse_character_pool()
{
	characters = killhouse_character_pool();
	for ( i = 0; i < characters.size; i++ )
		precachemodel( characters[ i ].body );
	precachemodel( "viewhands_black_kit" );
}

assign_blackout_campaign_characters()
{
	level endon( "game_ended" );
	if ( isdefined( level.iw3BlackoutCharacterAssignmentsApplied ) )
		return;

	for ( ;; )
	{
		ready = isdefined( level.loadoutComplete ) && isdefined( level.player );
		playersBySlot = [];
		if ( ready )
		{
			players = maps\_load::iw3_campaign_get_participants();
			for ( i = 0; i < players.size; i++ )
			{
				player = players[ i ];
				if ( !isdefined( player ) )
					continue;
				slot = player getentitynumber();
				if ( slot < 0 || slot > 3 )
					continue;
				if ( slot == 0 )
				{
					if ( player isbot() )
						continue;
				}
				else if ( !player isbot() || !isdefined( player.pers[ "isBotWarfare" ] ) || !player.pers[ "isBotWarfare" ]
					|| !isdefined( player.pers[ "iw3BlackoutStartingInventoryComplete" ] )
					|| !player.pers[ "iw3BlackoutStartingInventoryComplete" ] )
					continue;
				playersBySlot[ slot ] = player;
			}
			for ( slot = 0; slot < 4; slot++ )
			{
				if ( !isdefined( playersBySlot[ slot ] ) )
					ready = false;
			}
		}

		if ( ready )
			break;
		wait 0.1;
	}

	characters = blackout_character_pool();
	// Fisher-Yates gives four distinct selections from the complete authored
	// pool. If that draw contains only SAS, exchange one random slot with a
	// random unselected Loyalist so the squad always contains both factions.
	for ( i = characters.size - 1; i > 0; i-- )
	{
		j = randomint( i + 1 );
		temporary = characters[ i ];
		characters[ i ] = characters[ j ];
		characters[ j ] = temporary;
	}
	hasLoyalist = false;
	for ( i = 0; i < 4; i++ )
	{
		if ( characters[ i ].faction == "loyalist" )
			hasLoyalist = true;
	}
	if ( !hasLoyalist )
	{
		selectedSlot = randomint( 4 );
		unselectedLoyalist = 4 + randomint( characters.size - 4 );
		temporary = characters[ selectedSlot ];
		characters[ selectedSlot ] = characters[ unselectedLoyalist ];
		characters[ unselectedLoyalist ] = temporary;
	}

	for ( slot = 0; slot < 4; slot++ )
	{
		player = playersBySlot[ slot ];
		character = characters[ slot ];
		player setmodel( character.body );
		player attach( character.head, "", true );
		player setviewmodel( character.hands );
		println( "Blackout character assignment: slot " + slot + " id " + character.id + " body " + character.body + " head " + character.head + " hands " + character.hands + "." );
	}
	level.iw3BlackoutCharacterAssignmentsApplied = true;
}

assign_killhouse_campaign_characters()
{
	level endon( "game_ended" );
	if ( isdefined( level.iw3KillhouseCharacterAssignmentsApplied ) )
		return;

	for ( ;; )
	{
		ready = isdefined( level.loadoutComplete ) && isdefined( level.player );
		playersBySlot = [];
		if ( ready )
		{
			players = maps\_load::iw3_campaign_get_participants();
			for ( i = 0; i < players.size; i++ )
			{
				player = players[ i ];
				if ( !isdefined( player ) )
					continue;
				slot = player getentitynumber();
				if ( slot < 0 || slot > 3 )
					continue;
				if ( slot == 0 )
				{
					if ( player isbot() )
						continue;
				}
				else if ( player isbot() &&
					( !isdefined( player.pers[ "isBotWarfare" ] )
						|| !player.pers[ "isBotWarfare" ]
						|| !isdefined( player.pers[ "iw3KillhouseStartingInventoryComplete" ] )
						|| !player.pers[ "iw3KillhouseStartingInventoryComplete" ] ) )
					continue;
				playersBySlot[ slot ] = player;
			}
			for ( slot = 0; slot < 4; slot++ )
			{
				if ( !isdefined( playersBySlot[ slot ] ) )
					ready = false;
			}
		}

		if ( ready )
			break;
		wait 0.1;
	}

	characters = killhouse_character_pool();
	// Select four distinct retail CoD4 SAS player archetypes for the human and
	// three companions, matching Killhouse's authored black-kit hands.
	for ( i = characters.size - 1; i > 0; i-- )
	{
		j = randomint( i + 1 );
		temporary = characters[ i ];
		characters[ i ] = characters[ j ];
		characters[ j ] = temporary;
	}

	for ( slot = 0; slot < 4; slot++ )
	{
		player = playersBySlot[ slot ];
		character = characters[ slot ];
		player setmodel( character.body );
		player setviewmodel( character.hands );
		player.voice = "british";
		println( "Killhouse SAS character assignment: slot " + slot + " id " + character.id
			+ " body " + character.body + " hands " + character.hands + "." );
	}
	level.iw3KillhouseCharacterAssignmentsApplied = true;
}

// Keep the local campaign player on the same retail Zach character used by
// the autonomous companion. CoD4's allied marine aitypes author this complete
// model as their defaultmdl. The unified MP renderer obtains player models from
// the server entity's model configstring, so this uses the ordinary script
// setmodel path rather than a client-only appearance override.
apply_primary_player_model()
{
	level endon( "game_ended" );
	// Crew Expendable owns an authored SAS player model. The generic converted
	// Zach fallback is for campaign maps whose MP player entity has no authored
	// compatible character assignment; do not overwrite the Cargoship script's
	// SAS identity with a USMC model.
	if ( level.script == "cargoship" )
	{
		println( "IW3 campaign human client keeps the authored Cargoship SAS character model." );
		return;
	}
	for ( ;; )
	{
		// In the single-player campaign host, level.player may be a campaign
		// entity. Only accept it when it is the authoritative human client slot.
		if ( isdefined( level.player ) && level.player getentitynumber() == 0 )
		{
			level.player setmodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
			println( "IW3 campaign human client 0 assigned the converted USMC Zach MP-compatible character model." );
			return;
		}
		players = maps\_load::iw3_campaign_get_participants();
		if ( isdefined( players ) )
		{
			for ( i = 0; i < players.size; i++ )
			{
				player = players[ i ];
				if ( !isdefined( player ) || player isbot() || !isalive( player ) )
					continue;
				player setmodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
				println( "IW3 campaign human client " + player getentitynumber() + " assigned the converted USMC Zach MP-compatible character model." );
				return;
			}
		}
		wait 0.1;
	}
}

manage_bot_count()
{
	for ( ;; )
	{
		wait 0.5;
		desired = getdvarint( "iw3_campaign_bot_warfare_count" );
		if ( !isdefined( desired ) || desired < 0 )
			desired = 0;
		if ( desired > 3 )
			desired = 3;

		// The native bot manager can create the campaign test client before
		// this adapter's first tick. Adopt that live slot before considering a
		// new allocation so startup ordering cannot leave it unmanaged.
		players = getentarray( "player", "classname" );
		live = [];
		for ( i = 0; i < players.size; i++ )
		{
			bot = players[ i ];
			if ( !isdefined( bot ) || !bot isbot() )
				continue;
			if ( !isdefined( bot.pers[ "isBotWarfare" ] ) || !bot.pers[ "isBotWarfare" ] )
			{
				bot thread client_connected();
				continue;
			}
			live[ live.size ] = bot;
		}
		level.iw3CampaignBotWarfare.bots = live;

		// Kicked NA_BOT clients remain in CS_ZOMBIE for sv_zombietime.
		// Wait before recreating companions so the server can recycle their
		// original slots and the matching split observers retain correct owners.
		if ( live.size < desired && desired > level.iw3CampaignBotWarfare.requested )
		{
			zombieTime = getdvarint( "sv_zombietime" );
			if ( !isdefined( zombieTime ) || zombieTime < 0 )
				zombieTime = 0;
			wait zombieTime + 0.1;
			desired = getdvarint( "iw3_campaign_bot_warfare_count" );
			if ( !isdefined( desired ) || desired < 0 )
				desired = 0;
			if ( desired > 3 )
				desired = 3;
			players = getentarray( "player", "classname" );
			live = [];
			for ( i = 0; i < players.size; i++ )
			{
				bot = players[ i ];
				if ( isdefined( bot ) && bot isbot()
					&& isdefined( bot.pers[ "isBotWarfare" ] ) && bot.pers[ "isBotWarfare" ] )
					live[ live.size ] = bot;
			}
			level.iw3CampaignBotWarfare.bots = live;
		}

		while ( live.size > desired )
		{
			bot = live[ live.size - 1 ];
			live = array_remove( live, bot );
			level.iw3CampaignBotWarfare.bots = live;
			if ( isdefined( bot ) && isdefined( bot.pers[ "isBotWarfare" ] ) && bot.pers[ "isBotWarfare" ] )
			{
				println( "IW3 campaign bot count removing adapter-owned client slot " + bot getentitynumber() + "." );
				// Stop controller/upstream threads while the client entity is still valid.
				bot notify( "disconnect" );
				wait 0.05;
				kick( bot getentitynumber(), "EXE_PLAYERKICKED" );
				wait 0.2;
			}
		}

		while ( live.size < desired )
		{
			// The retail intro can move the human far above the map. Wait for
			// normal grounded movement and an actually clear navigable candidate.
			if ( !isdefined( level.player ) || !isalive( level.player ) || !level.player campaigncanspawncompanion() )
				break;
			previousCount = live.size;
			bot = addtestclient();
			if ( !isdefined( bot ) )
			{
				println( "IW3 Bot Warfare campaign adapter could not allocate a native test client." );
				break;
			}
			if ( !isdefined( bot.pers[ "isBotWarfare" ] ) )
				bot thread client_connected();
			wait 0.2;
			live = level.iw3CampaignBotWarfare.bots;
			// A test client can fail its final physical revalidation while
			// entering the world. Retry on a later manager tick rather than
			// allocating a burst of zombie slots in this loop.
			if ( live.size <= previousCount )
			{
				// A transient spawn revalidation failure must not permanently
				// satisfy the requested count. Let the next manager cycle retry
				// after the normal zombie-slot recycle delay.
				level.iw3CampaignBotWarfare.requested = live.size;
				break;
			}
		}
		level.iw3CampaignBotWarfare.requested = desired;

		if ( getdvarint( "iw3_campaign_bot_warfare_control_test" ) )
		{
			setdvar( "iw3_campaign_bot_warfare_control_test", 0 );
			if ( level.iw3CampaignBotWarfare.bots.size > 0 )
				level.iw3CampaignBotWarfare.bots[ 0 ] thread controlled_upstream_movement_test();
		}
	}
}

// Exercises upstream _bot_internal::botSetMoveTo and doBotMovement_loop.
// The BotBuiltinBotMovement helper then crosses the existing native bridge.
controlled_upstream_movement_test()
{
	self endon( "disconnect" );
	self endon( "death" );
	origin = self.origin;
	angles = self getplayerangles();
	direction = anglestoforward( ( 0, angles[ 1 ], 0 ) );
	goal = origin + ( direction[ 0 ], direction[ 1 ], 0 ) * 72;
	data = spawnstruct();
	data.wasmantling = false;
	data.i = 0;
	println( "IW3 Bot Warfare upstream movement entry begin: slot " + self getentitynumber() + " start " + origin + " goal " + goal );
	for ( tick = 0; tick < 12; tick++ )
	{
		self maps\mp\bots\_bot_internal::botSetMoveTo( goal );
		self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
		wait 0.05;
	}
	self botstop();
	self maps\mp\bots\_bot_internal::botSetMoveTo( self.origin );
	self setstance( "stand" );
	wait 0.2;
	println( "IW3 Bot Warfare upstream movement entry result: slot " + self getentitynumber() + " final " + self.origin + " normal stance " + self getstance() );
}

client_connected()
{
	if ( !isdefined( level.iw3CampaignBotWarfare ) || !self isbot() )
		return;
	if ( isdefined( self.pers[ "isBotWarfare" ] ) && self.pers[ "isBotWarfare" ] )
		return;

	// Keep the campaign companion identity separate from the upstream
	// multiplayer Bot Warfare isBotWarfare flag. The shared controller uses
	// that flag for every managed test client.
	self.pers[ "isIW3CampaignCompanion" ] = true;
	self.pers[ "isBotWarfare" ] = true;
	self.pers[ "isBot" ] = true;
	if ( level.script == "blackout" )
		self.pers[ "iw3BlackoutStartingInventoryComplete" ] = false;
	if ( level.script == "killhouse" )
		self.pers[ "iw3KillhouseStartingInventoryComplete" ] = false;
	if ( level.script == "bog_b" )
		self.pers[ "iw3BogBStartingInventoryComplete" ] = false;
	self maps\mp\bots\_bot::campaign_connected();
	self.bot.warfareVersion = level.bw_version;
	self.bot.connected = true;
	self.bot.idle = true;
	self.bot.nativeInput = true;
	println( "IW3 Bot Warfare autonomous campaign controller starting for slot " + self getentitynumber() + "." );

	// Crew Expendable uses the SAS loadout defined in maps/_loadout.gsc.
	primary = "m4_grenadier";
	sidearm = "beretta_mp";
	hands = "viewmodel_base_viewhands";
	if ( level.script == "cargoship" )
	{
		primary = "mp5_silencer";
		sidearm = "USP";
		hands = "viewhands_black_kit";
	}

	if ( level.script != "blackout" && level.script != "killhouse" && level.script != "bog_b" )
		self setmodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
	self takeallweapons();
	if ( level.script == "blackout" )
		self give_blackout_starting_inventory();
	else if ( level.script == "killhouse" )
		self give_killhouse_starting_inventory();
	else
	{
		self setviewmodel( hands );
		self giveweapon( sidearm );
		self giveweapon( primary );
		self giveweapon( "fraggrenade" );
		self giveweapon( "flash_grenade" );
		self givemaxammo( sidearm );
		self givemaxammo( primary );
		self givemaxammo( "fraggrenade" );
		self givemaxammo( "flash_grenade" );
		self setoffhandsecondaryclass( "flash" );
		self switchtoweapon( primary );
	}
	if ( level.script == "blackout" )
		self.pers[ "iw3BlackoutStartingInventoryComplete" ] = true;
	if ( level.script == "killhouse" )
		self.pers[ "iw3KillhouseStartingInventoryComplete" ] = true;
	if ( level.script == "bog_b" )
		self.pers[ "iw3BogBStartingInventoryComplete" ] = true;
	wait 0.1;
	if ( level.script == "blackout" )
		self log_blackout_starting_inventory();
	self thread campaign_companion_controller();

	level.iw3CampaignBotWarfare.bots[ level.iw3CampaignBotWarfare.bots.size ] = self;
	println( "IW3 Bot Warfare upstream modules registered campaign bot slot " + self getentitynumber() + "." );
}

// F.N.G. follows maps/_loadout.gsc: the two grenade classes exist with zero
// ammunition, and the rifle and sidearm are collected during the training.
give_killhouse_starting_inventory()
{
	self setviewmodel( "viewhands_black_kit" );
	self giveweapon( "fraggrenade" );
	self giveweapon( "flash_grenade" );
	self setweaponammostock( "fraggrenade", 0 );
	self setweaponammoclip( "fraggrenade", 0 );
	self setweaponammostock( "flash_grenade", 0 );
	self setweaponammoclip( "flash_grenade", 0 );
	self setoffhandsecondaryclass( "flash" );
}

// Blackout uses maps/_loadout.gsc for weapons and maps/_nightvision.gsc for
// action slot 1. Equipment retains the initial ammo from giveweapon.
give_blackout_starting_inventory()
{
	self giveweapon( "m4m203_silencer_reflex" );
	self givemaxammo( "m4m203_silencer_reflex" );
	self giveweapon( "m14_scoped_silencer_woodland" );
	self givemaxammo( "m14_scoped_silencer_woodland" );
	self giveweapon( "fraggrenade" );
	self giveweapon( "flash_grenade" );
	self setoffhandsecondaryclass( "flash" );
	self giveweapon( "c4" );
	self giveweapon( "claymore" );
	self setactionslot( 1, "nightvision" );
	self setactionslot( 2, "weapon", "c4" );
	self setactionslot( 3, "altMode" );
	self setactionslot( 4, "weapon", "claymore" );
	self switchtoweapon( "m4m203_silencer_reflex" );
}

log_blackout_starting_inventory()
{
	if ( !getdvarint( "iw3_campaign_bot_warfare_debug" ) )
		return;

	slot = self getentitynumber();
	println( "Blackout starting inventory slot " + slot + " current " + self getcurrentweapon() );
	weapons = self getweaponslist();
	for ( i = 0; i < weapons.size; i++ )
	{
		weapon = weapons[ i ];
		clip = self getweaponammoclip( weapon );
		stock = self getweaponammostock( weapon );
		println( "Blackout starting inventory slot " + slot + " weapon " + weapon + " clip " + clip + " stock " + stock );
	}
}

log_blackout_human_starting_inventory()
{
	level endon( "game_ended" );
	while ( !isdefined( level.loadoutComplete ) || !isdefined( level.player ) )
		wait 0.05;
	// The switch requested by the authored loadout is consumed on a later tick.
	wait 0.1;
	level.player log_blackout_starting_inventory();
}

// Companion movement uses per-query routes over the live campaign node graph.
// Combat target selection and aim/firing are handed to the upstream Bot Warfare
// target object and aim_loop, with native sentient hostility filtering.
campaign_companion_controller()
{
	self endon( "disconnect" );
	level endon( "game_ended" );
	data = spawnstruct();
	data.wasmantling = false;
	data.i = 0;
	nextRouteTime = 0;
	progressOrigin = self.origin;
	progressTime = gettime();
	recoveryUntil = 0;
	recoveryGoal = undefined;
	recoveryCount = 0;
	routeDestination = undefined;
	self thread maps\mp\bots\_bot_internal::reload_watch();
	self thread maps\mp\bots\_bot_internal::check_reload();
	self thread maps\mp\bots\_bot_internal::onWeaponChange();
	self thread maps\mp\bots\_bot_internal::onLastStand();
	self thread maps\mp\bots\_bot_internal::sprint_watch();
	self thread campaign_behavior();
	println( "IW3 campaign companion behavior active: weapon, sprint, tactical and idle decisions." );

	for ( ;; )
	{
		if ( !getdvarint( "iw3_campaign_bot_warfare_autonomy" ) )
		{
			self botstop();
			self maps\mp\bots\_bot_internal::fire( false );
			wait 0.2;
			continue;
		}
		// A roster participant assigned to independent campaign autonomy is
		// driven by campaign_player_bot_mode_controller. Do not let the regular
		// companion follow loop write movement for the same client.
		if ( self campaignbotmode() )
		{
			wait 0.1;
			continue;
		}

		if ( !isalive( self ) )
		{
			self.bot.target = undefined;
			self botstop();
			wait 0.2;
			continue;
		}

		if ( isdefined( self.lastStand ) && self.lastStand )
		{
			self.bot.target = undefined;
			self botmovement( 0, 0 );
			// Keep Bot Warfare's native aim/fire loop on the temporary pistol;
			// PM_LASTSTAND owns the limited downed movement and firing rules.
			self campaign_companion_combat_tick();
			wait 0.05;
			continue;
		}

		reviveTarget = self campaign_claim_downed_teammate();
		if ( isdefined( reviveTarget ) )
		{
			self.bot.target = undefined;
			self maps\mp\bots\_bot_internal::fire( false );
			if ( distance( self.origin, reviveTarget.origin ) <= getdvarfloat( "iw3_campaign_coop_revive_distance" )
				&& bullettracepassed( self getEyePos(), reviveTarget.origin + ( 0, 0, 20 ), false, reviveTarget ) )
			{
				self botmovement( 0, 0 );
				if ( !isdefined( self.bot.campaignReviveUseActive ) || !self.bot.campaignReviveUseActive )
					self thread campaign_bot_hold_revive( reviveTarget );
				wait 0.05;
				continue;
			}
		}
		else
			self maps\mp\bots\_bot_internal::fire( false );

		if ( !isdefined( reviveTarget ) )
			self campaign_companion_combat_tick();
		leader = campaign_companion_leader();
		followTarget = leader;
		if ( isdefined( reviveTarget ) )
			followTarget = reviveTarget;
		// One movement writer: short tactical or idle goals temporarily take
		// precedence over following, but never outside the leader's local area.
		if ( !isdefined( reviveTarget ) && isdefined( leader ) && isdefined( self.bot.campaignActivityGoal )
			&& gettime() < self.bot.campaignActivityUntil
			&& distance( self.origin, leader.origin ) < 550
			&& distance( self.bot.campaignActivityGoal, leader.origin ) < 550
			&& ( ( self.bot.campaignActivityCombat && isdefined( self.bot.target ) )
				|| ( !self.bot.campaignActivityCombat && !isdefined( self.bot.target ) ) ) )
		{
			self maps\mp\bots\_bot_internal::botSetMoveTo( self.bot.campaignActivityGoal );
			self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
			data.i += 0.05;
			progressOrigin = self.origin;
			progressTime = gettime();
			wait 0.05;
			continue;
		}
		if ( isdefined( leader ) && !isdefined( self.bot.campaignLeaderReported ) )
		{
			self.bot.campaignLeaderReported = true;
			println( "IW3 campaign companion bound to primary human player; native route following active." );
			// Exercise the live graph once even when the bot spawns inside its
			// follow radius. This is diagnostic only; the result is not moved to.
			self campaignpathfind( leader.origin );
		}
		else if ( !isdefined( leader ) && !isdefined( self.bot.campaignLeaderMissingReported ) )
		{
			self.bot.campaignLeaderMissingReported = true;
			println( "IW3 campaign companion has no active human leader yet." );
		}
		if ( isdefined( followTarget ) && gettime() >= nextRouteTime )
		{
			distanceToLeader = distance( self.origin, followTarget.origin );
			visibleLeader = bullettracepassed( self getEyePos(), followTarget getEyePos(), false, followTarget );
			approachDistance = 150;
			if ( isdefined( reviveTarget ) )
				approachDistance = 48;
			if ( distanceToLeader > approachDistance || !visibleLeader )
			{
				destination = followTarget.origin;
				// Preserve useful segments until the leader has moved substantially
				// or the route is consumed; do not restart on every update.
				if ( !isdefined( self.bot.campaign_route ) || self.bot.campaign_route_index >= self.bot.campaign_route.size
					|| !isdefined( routeDestination ) || distance( routeDestination, destination ) > 240
					|| ( isdefined( reviveTarget ) && ( !isdefined( self.bot.campaignRouteReviveTarget )
						|| self.bot.campaignRouteReviveTarget != reviveTarget ) )
					|| ( !isdefined( reviveTarget ) && isdefined( self.bot.campaignRouteReviveTarget ) ) )
				{
					self.bot.campaign_route = self campaignpathfind( destination );
					self.bot.campaign_route_index = 0;
					routeDestination = destination;
					self.bot.campaignRouteReviveTarget = reviveTarget;
				}
				nextRouteTime = gettime() + 1000;
			}
			else
			{
				self.bot.campaign_route = [];
				self.bot.campaign_route_index = 0;
				recoveryUntil = 0;
				progressOrigin = self.origin;
				progressTime = gettime();
				// BotUsercmdState carries movement and combat buttons together.
				// botstop() clears ADS/fire as well, racing the aim loop while the
				// companion is inside follow distance. Stop only the movement axes.
				self botmovement( 0, 0 );
				nextRouteTime = gettime() + 500;
			}
		}

		if ( isdefined( self.bot.campaign_route ) && self.bot.campaign_route.size > 0 )
		{
			while ( self.bot.campaign_route_index < self.bot.campaign_route.size
				&& distance( self.origin, self.bot.campaign_route[ self.bot.campaign_route_index ] ) < 48 )
				self.bot.campaign_route_index++;
			if ( self.bot.campaign_route_index < self.bot.campaign_route.size )
			{
				goal = self.bot.campaign_route[ self.bot.campaign_route_index ];
				if ( recoveryUntil > gettime() && isdefined( recoveryGoal ) )
					goal = recoveryGoal;
				self maps\mp\bots\_bot_internal::botSetMoveTo( goal );
				self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
				// Match upstream doBotMovement's seconds-based 50 ms clock.
				data.i += 0.05;
				if ( self ismantling() || self isonladder() )
				{
					progressOrigin = self.origin;
					progressTime = gettime();
				}
				else if ( gettime() - progressTime >= 3000 )
				{
					if ( distance( self.origin, progressOrigin ) < 32 )
					{
						recoveryCount++;
						self thread maps\mp\bots\_bot_internal::doMantle();
						recoveryGoal = self maps\mp\bots\_bot_internal::getRandomLargestStafe( 1 );
						recoveryUntil = gettime() + 800;
						if ( recoveryCount >= 2 )
						{
							self.bot.campaign_route = [];
							self.bot.campaign_route_index = 0;
							nextRouteTime = 0;
							recoveryCount = 0;
						}
						if ( getdvarint( "iw3_campaign_bot_warfare_debug" ) )
							println( "IW3 campaign companion movement stalled; attempting native jump and lateral recovery at " + self.origin );
					}
					else
						recoveryCount = 0;
					progressOrigin = self.origin;
					progressTime = gettime();
				}
			}
			else
				self botmovement( 0, 0 );
		}
		else
		{
			self botmovement( 0, 0 );
			progressOrigin = self.origin;
			progressTime = gettime();
		}

		wait 0.05;
	}
}

campaign_companion_leader()
{
	assignedLeader = self campaignbotleader();
	if ( assignedLeader >= 0 )
	{
		if ( isdefined( level.player ) && level.player getentitynumber() == assignedLeader && isalive( level.player ) )
			return level.player;
		players = maps\_load::iw3_campaign_get_participants();
		for ( i = 0; i < players.size; i++ )
		{
			player = players[ i ];
			if ( isdefined( player ) && player getentitynumber() == assignedLeader && isalive( player ) )
				return player;
		}
		return undefined;
	}
	// CoD4 campaign keeps its primary human on level.player instead of
	// maintaining the multiplayer level.players array used by Bot Warfare.
	if ( isdefined( level.player ) && level.player != self && isalive( level.player ) )
		return level.player;
	players = maps\_load::iw3_campaign_get_participants();
	for ( i = 0; i < players.size; i++ )
	{
		player = players[ i ];
		if ( !isdefined( player ) || player == self || player isbot() || !isalive( player ) )
			continue;
		return player;
	}
	return undefined;
}

campaign_companion_combat_tick()
{
	target = self campaignenemy( self.pers[ "bots" ][ "skill" ][ "dist_max" ] );
	if ( !isdefined( target ) )
	{
		self campaign_combat_diagnostic( undefined, "no_hostile_target", false );
		self.bot.target = undefined;
		self maps\mp\bots\_bot_internal::fire( false );
		self maps\mp\bots\_bot_internal::aim_loop();
		return;
	}

	// An LOS test ignores only the hostile actor itself; allied players and
	// campaign Marines remain physical obstruction checks before Bot Warfare fires.
	eye = self getEyePos();
	point = target.origin + ( 0, 0, 36 );
	if ( !bullettracepassed( eye, point, false, target ) )
	{
		reason = "line_of_fire_blocked";
		if ( getdvarint( "iw3_campaign_bot_warfare_debug" ) )
		{
			trace = bullettrace( eye, point, false, target );
			if ( isdefined( trace[ "entity" ] ) )
				reason += "_by_" + trace[ "entity" ] getentitynumber() + "_" + trace[ "entity" ].classname;
			else
				reason += "_by_world";
		}
		self campaign_combat_diagnostic( target, reason, false );
		self.bot.target = undefined;
		self maps\mp\bots\_bot_internal::fire( false );
		return;
	}

	key = target getentitynumber() + "";
	if ( !isdefined( self.bot.target ) || !isdefined( self.bot.target.entity ) || self.bot.target.entity != target )
	{
		self.bot.target = self maps\mp\bots\_bot_internal::createTargetObj( target, gettime() );
		self.bot.target.time = gettime();
		self.bot.target.campaignKey = key;
		self.bot.target.campaignActor = true;
	}

	self.bot.target.dist = distancesquared( self.origin, target.origin );
	self.bot.target.last_seen_pos = target.origin;
	self.bot.target.trace_time += 50;
	self.bot.target.trace_time_time = gettime();
	self.bot.target.no_trace_time = 0;
	self.bot.target.bone = undefined;
	// Keep the upstream moderate-skill initial reaction delay when switching
	// campaign actor targets; aim_loop supplies the ongoing reaction delay.
	if ( gettime() - self.bot.target.time < self.pers[ "bots" ][ "skill" ][ "init_react_time" ] )
	{
		self campaign_combat_diagnostic( target, "initial_reaction", false );
		self maps\mp\bots\_bot_internal::fire( false );
		return;
	}
	self maps\mp\bots\_bot_internal::aim_loop();
	self campaign_combat_diagnostic( target, "visible_target", true );
}

// Small campaign adapter for upstream decisions. It supplies local goals to
// the existing route owner; it never starts MP walk/objective controllers.
campaign_behavior()
{
	self endon( "disconnect" );
	self endon( "death" );
	level endon( "game_ended" );
	skill = getdvarint( "iw3_campaign_bot_skill" );
	if ( skill < 1 || skill > 7 )
		skill = 4;
	self.pers[ "bots" ][ "skill" ][ "base" ] = skill;
	// Upstream difficulty() applies the normal MP skill profiles. Skill and
	// the per-client behavioral tendencies below are deliberately separate.
	self thread maps\mp\bots\_bot_script::difficulty();
	self.bot.campaignPersonality = randomintrange( -15, 16 );
	self.bot.campaignActivityUntil = 0;
	self.bot.campaignActivityCombat = false;
	lastReload = 0;
	lastSprint = 0;
	for ( ;; )
	{
		wait 1;
		if ( !getdvarint( "iw3_campaign_bot_warfare_autonomy" ) || !isalive( self )
			|| ( isdefined( self.lastStand ) && self.lastStand ) )
			continue;
		leader = campaign_companion_leader();
		if ( !isdefined( leader ) )
			continue;
		weapon = self getcurrentweapon();
		if ( weapon != "none" && weapon != "" )
		{
			clip = self getweaponammoclip( weapon );
			stock = self getweaponammostock( weapon );
			if ( clip == 0 && stock > 0 && !self.bot.isreloading && gettime() - lastReload > 4000 )
			{
				lastReload = gettime();
				self thread maps\mp\bots\_bot_internal::reload();
			}
			else if ( clip == 0 && stock == 0 )
			{
				// Keep mission equipment intact; switch only between the known
				// campaign primary and sidearm when the other has ammunition.
				if ( weapon == "m4_grenadier" && self getammocount( "beretta_mp" ) > 0 )
					self switchtoweapon( "beretta_mp" );
				else if ( weapon == "beretta_mp" && self getammocount( "m4_grenadier" ) > 0 )
					self switchtoweapon( "m4_grenadier" );
			}
		}
		dist = distance( self.origin, leader.origin );
		if ( dist > 350 && !isdefined( self.bot.target ) && !self.bot.isreloading
			&& gettime() - lastSprint > 5000 && randomint( 100 ) < self.pers[ "bots" ][ "behavior" ][ "sprint" ] )
		{
			// Sprint only when already facing the route, as upstream stance does.
			if ( isdefined( self.bot.moveto ) && getConeDot( self.bot.moveto, self.origin, self getplayerangles() ) > 0.75 )
			{
				lastSprint = gettime();
				self thread maps\mp\bots\_bot_internal::sprint();
			}
		}
		if ( gettime() < self.bot.campaignActivityUntil || dist > 350 || self ismantling() || self isonladder() )
			continue;
		if ( isdefined( self.bot.target ) && isdefined( self.bot.target.entity ) )
		{
			if ( randomint( 100 ) < self.pers[ "bots" ][ "behavior" ][ "strafe" ] + self.bot.campaignPersonality )
			{
				// Same lateral trace selection as upstream strafe(), bounded to
				// a short movement goal and owned by the campaign controller.
				ang = vectortoangles( self.bot.target.entity.origin - self.origin );
				start = self.origin + ( 0, 0, 16 );
				left = bullettrace( start, start + anglestoforward( ( 0, ang[ 1 ] + 90, 0 ) ) * 120, false, self );
				right = bullettrace( start, start + anglestoforward( ( 0, ang[ 1 ] - 90, 0 ) ) * 120, false, self );
				goal = left[ "position" ];
				if ( right[ "fraction" ] > left[ "fraction" ] )
					goal = right[ "position" ];
				self.bot.campaignActivityGoal = goal;
				self.bot.campaignActivityCombat = true;
				self.bot.campaignActivityUntil = gettime() + 1200;
			}
			if ( randomint( 100 ) < self.pers[ "bots" ][ "behavior" ][ "crouch" ] )
				self maps\mp\bots\_bot_internal::crouch();
			continue;
		}
		if ( dist > 150 || !bullettracepassed( self getEyePos(), leader getEyePos(), false, leader ) )
		{
			if ( self getstance() != "stand" )
				self maps\mp\bots\_bot_internal::stand();
			continue;
		}
		// The upstream no-waypoint walk uses short player-physics traces.
		// Give it a local destination occasionally; following can interrupt it.
		if ( randomint( 100 ) < 12 + self.bot.campaignPersonality )
		{
			dir = ( 0, randomintrange( -180, 180 ), 0 );
			start = self.origin + ( 0, 0, 32 );
			goal = playerphysicstrace( start, start + anglestoforward( dir ) * 72, false, self );
			goal = physicstrace( goal + ( 0, 0, 50 ), goal - ( 0, 0, 40 ), false, self );
			self.bot.campaignActivityGoal = goal;
			self.bot.campaignActivityCombat = false;
			self.bot.campaignActivityUntil = gettime() + 1000;
		}
		else if ( randomint( 100 ) < 10 )
			self thread maps\mp\bots\_bot_internal::bot_lookat( leader getEyePos(), self.pers[ "bots" ][ "skill" ][ "aim_time" ] );
		else if ( randomint( 100 ) < self.pers[ "bots" ][ "behavior" ][ "jump" ] / 20 )
			self thread maps\mp\bots\_bot_internal::jump();
		else if ( self getstance() != "stand" && randomint( 100 ) < 20 )
			self maps\mp\bots\_bot_internal::stand();
	}
}

// Cooperative campaign survival. Difficulty and native damage remain owned
// by retail _gameskill.gsc and G_DamageClient; this adapter adds only the new
// down/revive/failure policy for genuine player clients.
campaign_coop_survival_manager()
{
	level endon( "game_ended" );
	for ( ;; )
	{
		players = maps\_load::iw3_campaign_get_participants();
		participants = 0;
		allDown = true;
		for ( i = 0; i < players.size; i++ )
		{
			player = players[ i ];
			if ( !isdefined( player ) || player.sessionstate != "playing" || !isalive( player ) )
				continue;
			participants++;
			if ( !isdefined( player.iw3CampaignSurvivalStarted ) )
			{
				player.iw3CampaignSurvivalStarted = true;
				player thread campaign_player_survival_controller();
			}
			if ( !isdefined( player.lastStand ) || !player.lastStand )
				allDown = false;
			if ( isdefined( player.coopReviver )
				&& ( !isalive( player.coopReviver ) || player.coopReviver.sessionstate != "playing" ) )
			{
				player.coopReviver = undefined;
				player.coopReviveStartedAt = undefined;
				player.coopReviveProgress = 0;
			}
		}

		if ( participants > 0 && allDown
			&& !isdefined( level.iw3CampaignCoopFailureStarted )
			&& ( !isdefined( level.missionfailed ) || !level.missionfailed ) )
		{
			level.iw3CampaignCoopFailureStarted = true;
			level thread campaign_coop_fail_and_restart();
		}
		wait 0.1;
	}
}

campaign_player_survival_controller()
{
	self endon( "disconnect" );
	self thread campaign_player_damage_watch();
	self thread campaign_player_health_regen();
	if ( !self isbot() )
		self thread campaign_player_revival_input_and_hud();
	if ( !isdefined( self.lastStand ) )
		self.lastStand = false;
}

campaign_player_damage_watch()
{
	self endon( "disconnect" );
	for ( ;; )
	{
		self waittill( "damage", amount, attacker, direction, point );
		self.iw3CampaignLastDamageTime = gettime();
	}
}

// CoD4 SP uses a 100-point normal health pool. _gameskill.gsc scales incoming
// damage by difficulty and supplies these timing values; this per-client loop
// preserves its 2-second/3-second regular delays and five-second low-health
// recovery for every cooperative participant.
campaign_player_health_regen()
{
	self endon( "disconnect" );
	if ( !isdefined( self.iw3CampaignLastDamageTime ) )
		self.iw3CampaignLastDamageTime = -100000;
	lastObservedHealth = self.health;
	for ( ;; )
	{
		wait 0.05;
		if ( !isalive( self ) || ( isdefined( self.lastStand ) && self.lastStand ) )
		{
			lastObservedHealth = self.health;
			continue;
		}

		if ( self.health < lastObservedHealth )
			self.iw3CampaignLastDamageTime = gettime();
		lastObservedHealth = self.health;

		maxHealth = self.maxHealth;
		if ( maxHealth <= 0 )
			continue;
		if ( self.health <= 1 )
		{
			self setnormalhealth( 2 / maxHealth );
			self.iw3CampaignLastDamageTime = gettime();
			lastObservedHealth = self.health;
			continue;
		}

		healthFraction = self getnormalhealth();
		if ( healthFraction >= 1 )
			continue;
		regularDelay = 2000;
		if ( isdefined( level.playerHealth_RegularRegenDelay ) )
			regularDelay = level.playerHealth_RegularRegenDelay;
		else
		{
			gameskill = getdvarint( "g_gameskill" );
			if ( gameskill == 0 )
				regularDelay = 3000;
			else if ( gameskill >= 2 )
				regularDelay = 1200;
		}
		longDelay = 5000;
		if ( isdefined( level.longRegenTime ) )
			longDelay = level.longRegenTime;
		if ( gettime() - self.iw3CampaignLastDamageTime < regularDelay )
			continue;

		overlayCutoff = 0.2;
		if ( isdefined( level.healthOverlayCutoff ) )
			overlayCutoff = level.healthOverlayCutoff;
		else
		{
			gameskill = getdvarint( "g_gameskill" );
			if ( gameskill == 0 )
				overlayCutoff = 0.01;
			else if ( gameskill == 2 )
				overlayCutoff = 0.3;
			else if ( gameskill >= 3 )
				overlayCutoff = 0.5;
		}
		if ( healthFraction > overlayCutoff )
			self setnormalhealth( 1.0 );
		else if ( gettime() - self.iw3CampaignLastDamageTime >= longDelay )
		{
			recoveredFraction = healthFraction + 0.1;
			if ( recoveredFraction > 1.0 )
				recoveredFraction = 1.0;
			self setnormalhealth( recoveredFraction );
		}
	}
}

campaign_player_revival_input_and_hud()
{
	self endon( "disconnect" );
	hud = newClientHudElem( self );
	hud.horzAlign = "center";
	hud.vertAlign = "middle";
	hud.x = 0;
	hud.y = 104;
	hud.font = "default";
	hud.fontScale = 1.4;
	hud.alignX = "center";
	hud.color = ( 1, 1, 1 );
	hud.alpha = 0;
	hud.sort = 20;
	self.iw3CampaignCoopHud = hud;

	for ( ;; )
	{
		self iw3campaignsetreviveusepriority( false );
		if ( !isalive( self ) )
		{
			self campaign_release_revive_claim();
			hud.alpha = 0;
			wait 0.05;
			continue;
		}
		if ( isdefined( self.lastStand ) && self.lastStand )
		{
			self campaign_release_revive_claim();
			hud settext( "DOWNED - WAIT FOR A TEAMMATE" );
			hud.alpha = 1;
			wait 0.05;
			continue;
		}

		target = self campaign_nearest_downed( getdvarfloat( "iw3_campaign_coop_revive_distance" ) );
		if ( isdefined( target ) )
		{
			if ( self usebuttonpressed() )
			{
				if ( !isdefined( target.coopReviver ) || target.coopReviver == self
					|| target.coopReviver isbot() )
				{
					if ( isdefined( target.coopReviver ) && target.coopReviver != self
						&& isdefined( target.coopReviver.bot ) )
						target.coopReviver.bot.campaignReviveTarget = undefined;
					target.coopReviver = self;
					self.iw3CampaignReviveTarget = target;
				}
			}
			else
				self campaign_release_revive_claim();

			if ( !isdefined( target.coopReviver ) || target.coopReviver == self || target.coopReviver isbot() )
			{
				self iw3campaignsetreviveusepriority( true );
				progress = 0;
				if ( isdefined( target.coopReviveProgress ) )
					progress = target.coopReviveProgress;
				hud settext( "HOLD USE TO REVIVE - " + int( progress * 100 ) + "%" );
			}
			else
			{
				if ( isdefined( target.coopReviver ) )
					hud settext( "TEAMMATE DOWN - BEING REVIVED" );
				else
					hud settext( "TEAMMATE DOWN - " + target getentitynumber() );
			}
			hud.alpha = 1;
		}
		else
		{
			self campaign_release_revive_claim();
			hud.alpha = 0;
		}
		wait 0.05;
	}
}

campaign_release_revive_claim()
{
	if ( !isdefined( self.iw3CampaignReviveTarget ) )
		return;
	target = self.iw3CampaignReviveTarget;
	if ( isdefined( target ) && isdefined( target.coopReviver ) && target.coopReviver == self )
	{
		target.coopReviver = undefined;
		target.coopReviveStartedAt = undefined;
		target.coopReviveProgress = 0;
	}
	self.iw3CampaignReviveTarget = undefined;
}

campaign_nearest_downed( maxDistance )
{
	players = getentarray( "player", "classname" );
	best = undefined;
	bestDistance = maxDistance + 1;
	for ( i = 0; i < players.size; i++ )
	{
		player = players[ i ];
		if ( !isdefined( player ) || player == self || player.sessionstate != "playing"
			|| !isalive( player ) || !isdefined( player.lastStand ) || !player.lastStand
			|| player.team != self.team )
			continue;
		if ( isdefined( player.coopReviver ) && player.coopReviver != self && !( player.coopReviver isbot() ) )
			continue;
		dist = distance( self.origin, player.origin );
		if ( dist < bestDistance )
		{
			best = player;
			bestDistance = dist;
		}
	}
	return best;
}

campaign_claim_downed_teammate()
{
	players = getentarray( "player", "classname" );
	best = undefined;
	bestDistance = 1000000;
	for ( i = 0; i < players.size; i++ )
	{
		player = players[ i ];
		if ( !isdefined( player ) || player == self || player.sessionstate != "playing"
			|| !isalive( player ) || !isdefined( player.lastStand ) || !player.lastStand
			|| player.team != self.team )
			continue;
		if ( isdefined( player.coopReviver ) && player.coopReviver != self )
			continue;
		dist = distance( self.origin, player.origin );
		if ( dist < bestDistance )
		{
			best = player;
			bestDistance = dist;
		}
	}

	if ( isdefined( self.bot.campaignReviveTarget )
		&& ( !isdefined( best ) || self.bot.campaignReviveTarget != best ) )
	{
		oldTarget = self.bot.campaignReviveTarget;
		if ( isdefined( oldTarget ) && isdefined( oldTarget.coopReviver ) && oldTarget.coopReviver == self )
		{
			oldTarget.coopReviver = undefined;
			oldTarget.coopReviveStartedAt = undefined;
			oldTarget.coopReviveProgress = 0;
		}
	}
	self.bot.campaignReviveTarget = best;
	if ( isdefined( best ) )
		best.coopReviver = self;
	return best;
}

campaign_bot_hold_revive( target )
{
	self endon( "disconnect" );
	self.bot.campaignReviveUseActive = true;
	if ( !isdefined( target ) || !isalive( self ) || !isalive( target ) )
	{
		self.bot.campaignReviveUseActive = false;
		return;
	}
	if ( !isdefined( target.coopReviver ) || target.coopReviver == self )
		target.coopReviver = self;
	if ( isdefined( target.coopReviver ) && target.coopReviver == self )
	{
		self iw3campaignsetreviveusepriority( true );
		self maps\mp\bots\_bot_internal::use( getdvarfloat( "iw3_campaign_coop_revive_time" ) + 0.25 );
		self iw3campaignsetreviveusepriority( false );
	}
	self.bot.campaignReviveUseActive = false;
	if ( isdefined( target ) && isdefined( target.coopReviver ) && target.coopReviver == self
		&& isdefined( target.lastStand ) && target.lastStand )
	{
		target.coopReviver = undefined;
		target.coopReviveStartedAt = undefined;
		target.coopReviveProgress = 0;
	}
}

CodeCallback_PlayerLastStand( inflictor, attacker, damage, meansOfDeath, weapon, direction, hitLocation, psOffsetTime, deathAnimDuration )
{
	if ( isdefined( self.iw3CampaignDowned ) && self.iw3CampaignDowned )
		return;
	if ( !self campaign_has_eligible_reviver() )
	{
		println( "IW3 campaign participant " + self getentitynumber() + " has no eligible co-op reviver; using the retail no-Last-Stand death path." );
		self.lastStandParams = spawnstruct();
		self.lastStandParams.eInflictor = inflictor;
		self.lastStandParams.attacker = attacker;
		self.lastStandParams.iDamage = damage;
		self.lastStandParams.sMeansOfDeath = meansOfDeath;
		self.lastStandParams.sWeapon = weapon;
		self.lastStandParams.vDir = direction;
		self.lastStandParams.sHitLoc = hitLocation;
		self.lastStandParams.lastStandStartTime = gettime();
		self.useLastStandParams = true;
		// _globallogic.gsc's ensureLastStandParamsValidity() is not loaded by
		// the dedicated IW3 campaign script set; reproduce its one guarantee.
		if ( !isdefined( self.lastStandParams.attacker ) )
			self.lastStandParams.attacker = self;
		self suicide();
		if ( !isdefined( level.iw3CampaignCoopFailureStarted )
			&& ( !isdefined( level.missionfailed ) || !level.missionfailed ) )
		{
			level.iw3CampaignCoopFailureStarted = true;
			level thread campaign_coop_fail_and_restart();
		}
		return;
	}
	self.iw3CampaignDowned = true;
	self.iw3CampaignSavedWeapon = self getcurrentweapon();
	self.iw3CampaignHadBeretta = self hasweapon( "beretta_mp" );
	if ( !self.iw3CampaignHadBeretta )
	{
		self giveweapon( "beretta_mp" );
		self givemaxammo( "beretta_mp" );
	}
	self.lastStand = true;
	self.health = 1;
	self switchtoweapon( "beretta_mp" );
	self.coopReviver = undefined;
	self.coopReviveStartedAt = undefined;
	self.coopReviveProgress = 0;
	self thread campaign_coop_downed_target_watch();
	println( "IW3 campaign participant " + self getentitynumber() + " entered native Last Stand; retained loadout and enabled co-op revival." );
}

campaign_has_eligible_reviver()
{
	players = maps\_load::iw3_campaign_get_participants();
	for ( i = 0; i < players.size; i++ )
	{
		player = players[ i ];
		if ( !isdefined( player ) || player == self || player.sessionstate != "playing" || !isalive( player )
			|| player.team != self.team || ( isdefined( player.lastStand ) && player.lastStand ) )
			continue;
		return true;
	}
	return false;
}

campaign_coop_downed_target_watch()
{
	self endon( "disconnect" );
	self endon( "iw3_campaign_revived" );
	for ( ;; )
	{
		if ( !isdefined( self.lastStand ) || !self.lastStand )
			return;
		reviver = self.coopReviver;
		if ( isdefined( reviver ) && reviver != self && reviver.sessionstate == "playing"
			&& isalive( reviver ) && ( !isdefined( reviver.lastStand ) || !reviver.lastStand )
			&& reviver.team == self.team
			&& distance( reviver.origin, self.origin ) <= getdvarfloat( "iw3_campaign_coop_revive_distance" )
			&& reviver usebuttonpressed() )
		{
			if ( !isdefined( self.coopReviveStartedAt ) )
				self.coopReviveStartedAt = gettime();
			reviveTime = getdvarfloat( "iw3_campaign_coop_revive_time" ) * 1000;
			self.coopReviveProgress = ( gettime() - self.coopReviveStartedAt ) / reviveTime;
			if ( self.coopReviveProgress >= 1 )
			{
				self iw3campaignreviveplayer( reviver );
				self.lastStand = false;
				self.iw3CampaignDowned = false;
				self.iw3CampaignLastDamageTime = gettime();
				self.coopReviver = undefined;
				self.coopReviveStartedAt = undefined;
				self.coopReviveProgress = 0;
				self notify( "iw3_campaign_revived", reviver );
				self thread campaign_coop_restore_weapon();
				println( "IW3 campaign participant " + self getentitynumber() + " revived by participant " + reviver getentitynumber() + "." );
				return;
			}
		}
		else
		{
			if ( isdefined( reviver ) && isdefined( reviver.iw3CampaignReviveTarget )
				&& reviver.iw3CampaignReviveTarget == self )
				reviver.iw3CampaignReviveTarget = undefined;
			self.coopReviveStartedAt = undefined;
			self.coopReviveProgress = 0;
			if ( isdefined( reviver ) && isdefined( self.coopReviver ) && self.coopReviver == reviver )
				self.coopReviver = undefined;
		}
		wait 0.05;
	}
}

campaign_coop_restore_weapon()
{
	if ( isdefined( self.iw3CampaignSavedWeapon ) && self.iw3CampaignSavedWeapon != "none"
		&& self hasweapon( self.iw3CampaignSavedWeapon ) )
		self switchtoweapon( self.iw3CampaignSavedWeapon );
	if ( isdefined( self.iw3CampaignHadBeretta ) && !self.iw3CampaignHadBeretta
		&& self hasweapon( "beretta_mp" ) )
		self takeweapon( "beretta_mp" );
	self.iw3CampaignSavedWeapon = undefined;
	self.iw3CampaignHadBeretta = undefined;
	self.iw3CampaignDowned = false;
}

campaign_coop_fail_and_restart()
{
	level endon( "game_ended" );
	if ( isdefined( level.nextmission ) )
		return;
	println( "IW3 campaign co-op: every active participant is down; invoking the retail mission-failure presentation before restarting the current level." );
	level thread maps\_utility::missionFailedWrapper();
	wait 4.0;
	if ( !isdefined( level.nextmission ) )
		map_restart();
}

campaign_combat_diagnostic( target, reason, visible )
{
	if ( !getdvarint( "iw3_campaign_bot_warfare_debug" ) )
		return;
	if ( isdefined( self.bot.campaignCombatDiagnosticTime )
		&& gettime() - self.bot.campaignCombatDiagnosticTime < 1000 )
		return;
	self.bot.campaignCombatDiagnosticTime = gettime();

	targetDescription = "none";
	if ( isdefined( target ) )
		targetDescription = target getentitynumber() + "/team_" + target.team;
	weapon = self getcurrentweapon();
	clip = self getweaponammoclip( weapon );
	stock = self getweaponammostock( weapon );
	attack = self attackbuttonpressed();
	cone = 0;
	distanceSq = 0;
	traceTime = 0;
	if ( isdefined( target ) )
	{
		cone = getConeDot( target.origin + ( 0, 0, 36 ), self getEyePos(), self getplayerangles() );
		distanceSq = distancesquared( self.origin, target.origin );
		if ( isdefined( self.bot.target ) )
			traceTime = self.bot.target.trace_time;
	}
	println( "IW3 campaign combat diagnostic: bot=" + self getentitynumber()
		+ " reason=" + reason + " target=" + targetDescription
		+ " visible=" + visible + " weapon=" + weapon
		+ " clip=" + clip + " stock=" + stock
		+ " attack=" + attack + " ads=" + self playerads()
		+ " cone=" + cone + " distSq=" + distanceSq
		+ " traceTime=" + traceTime + " angles=" + self getplayerangles() );
}

client_disconnected()
{
	if ( !isdefined( level.iw3CampaignBotWarfare ) || !isdefined( self.pers[ "isBotWarfare" ] ) )
		return;
	self.pers[ "isBotWarfare" ] = false;
	self.pers[ "isIW3CampaignCompanion" ] = undefined;
	self maps\mp\bots\_bot::campaign_disconnected();
	for ( i = 0; i < level.iw3CampaignBotWarfare.bots.size; i++ )
	{
		if ( isdefined( level.iw3CampaignBotWarfare.bots[ i ] ) && level.iw3CampaignBotWarfare.bots[ i ] == self )
			level.iw3CampaignBotWarfare.bots[ i ] = undefined;
	}
}

native_printconsole( text )
{
	println( text );
}

native_fileexists( file )
{
	handle = fs_fopen( file, "read" );
	if ( handle < 0 )
		return false;
	fs_fclose( handle );
	return true;
}

native_botaction( action ) { self botaction( action ); }
native_botmovement( forward, right ) { self botmovement( forward, right ); }
native_botstop() { self botstop(); }
native_botmoveto( where ) { /* Kisak has no separate bot destination command. */ }
native_botmeleeparams( yaw, distance ) { /* Native melee uses ordinary player movement/action input. */ }
native_botangles( angles ) { self setplayerangles( angles ); }
native_isbot() { return self isbot(); }

native_fs_fopen( file, mode )
{
	handle = fs_fopen( file, mode );
	if ( handle < 0 )
		return 0;
	return handle + 1;
}

native_fs_fclose( handle ) { fs_fclose( handle - 1 ); }

native_fs_readline( handle )
{
	fileIndex = handle - 1;
	fieldCount = fs_freadln( fileIndex );
	if ( fieldCount < 0 )
		return undefined;
	line = fs_fgetarg( fileIndex, 0 );
	for ( i = 1; i < fieldCount; i++ )
		line += "," + fs_fgetarg( fileIndex, i );
	return line;
}
