// Campaign compatibility entry point for upstream IW3 Bot Warfare 2.3.0.
// Campaign player creation, USMC model, M4-grenadier loadout and native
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

	precachemodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
	maps\mp\bots\_bot::campaign_init();
	level thread apply_primary_player_model();
	level thread manage_bot_count();
	println( "IW3 Bot Warfare campaign compatibility ready; companion autonomy is controlled by iw3_campaign_bot_warfare_autonomy." );
}

// Keep the local campaign player on the same converted Zach character used by
// the autonomous companion. The unified MP renderer obtains player models from
// the server entity's model configstring, so this uses the ordinary script
// setmodel path rather than a client-only appearance override.
apply_primary_player_model()
{
	level endon( "game_ended" );
	for ( ;; )
	{
		// In the single-player campaign host, level.player may be a campaign
		// entity. Only accept it when it is the authoritative human client slot.
		if ( isdefined( level.player ) && level.player getentitynumber() == 0 )
		{
			level.player setmodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
			println( "IW3 campaign human client 0 assigned the converted USMC Zach character model." );
			return;
		}
		if ( isdefined( level.players ) )
		{
			for ( i = 0; i < level.players.size; i++ )
			{
				player = level.players[ i ];
				if ( !isdefined( player ) || player isbot() || !isalive( player ) )
					continue;
				player setmodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
				println( "IW3 campaign human client " + player getentitynumber() + " assigned the converted USMC Zach character model." );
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
		if ( desired > 32 )
			desired = 32;

		live = [];
		for ( i = 0; i < level.iw3CampaignBotWarfare.bots.size; i++ )
		{
			bot = level.iw3CampaignBotWarfare.bots[ i ];
			if ( isdefined( bot ) && isdefined( bot.pers[ "isBotWarfare" ] ) && bot.pers[ "isBotWarfare" ] )
				live[ live.size ] = bot;
		}
		level.iw3CampaignBotWarfare.bots = live;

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

	self.pers[ "isBotWarfare" ] = true;
	self.pers[ "isBot" ] = true;
	self maps\mp\bots\_bot::campaign_connected();
	self.bot.warfareVersion = level.bw_version;
	self.bot.connected = true;
	self.bot.idle = true;
	self.bot.nativeInput = true;
	println( "IW3 Bot Warfare autonomous campaign controller starting for slot " + self getentitynumber() + "." );

	// Preserve Build 72's campaign-only character and loadout initialization.
	self setmodel( "body_complete_sp_usmc_zach_as_mp_hitbox" );
	self takeallweapons();
	self giveweapon( "Beretta" );
	self giveweapon( "m4_grenadier" );
	self giveweapon( "fraggrenade" );
	self giveweapon( "flash_grenade" );
	self givemaxammo( "Beretta" );
	self givemaxammo( "m4_grenadier" );
	self givemaxammo( "fraggrenade" );
	self givemaxammo( "flash_grenade" );
	self setoffhandsecondaryclass( "flash" );
	self switchtoweapon( "m4_grenadier" );
	wait 0.1;
	self thread campaign_companion_controller();

	level.iw3CampaignBotWarfare.bots[ level.iw3CampaignBotWarfare.bots.size ] = self;
	println( "IW3 Bot Warfare upstream modules registered campaign bot slot " + self getentitynumber() + " (USMC, M4-grenadier)." );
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

	for ( ;; )
	{
		if ( !getdvarint( "iw3_campaign_bot_warfare_autonomy" ) )
		{
			self botstop();
			self maps\mp\bots\_bot_internal::fire( false );
			wait 0.2;
			continue;
		}

		if ( !isalive( self ) )
		{
			self.bot.target = undefined;
			self botstop();
			wait 0.2;
			continue;
		}

		self campaign_companion_combat_tick();
		leader = campaign_companion_leader();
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
		if ( isdefined( leader ) && gettime() >= nextRouteTime )
		{
			distanceToLeader = distance( self.origin, leader.origin );
			if ( distanceToLeader > 150 )
			{
				destination = leader.origin;
				if ( distanceToLeader < 850 )
				{
					leaderAngles = leader getplayerangles();
					behind = anglestoforward( ( 0, leaderAngles[ 1 ], 0 ) );
					destination = leader.origin - ( behind[ 0 ], behind[ 1 ], 0 ) * 115;
				}
				self.bot.campaign_route = self campaignpathfind( destination );
				self.bot.campaign_route_index = 0;
				self.bot.campaign_route_time = gettime();
				nextRouteTime = gettime() + 750;
			}
			else
			{
				self.bot.campaign_route = [];
				self.bot.campaign_route_index = 0;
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
				self maps\mp\bots\_bot_internal::botSetMoveTo( self.bot.campaign_route[ self.bot.campaign_route_index ] );
				self maps\mp\bots\_bot_internal::doBotMovement_loop( data );
			}
			else
				self botmovement( 0, 0 );
		}
		else
			self botmovement( 0, 0 );

		wait 0.05;
	}
}

campaign_companion_leader()
{
	// CoD4 campaign keeps its primary human on level.player instead of
	// maintaining the multiplayer level.players array used by Bot Warfare.
	if ( isdefined( level.player ) && level.player != self && isalive( level.player ) )
		return level.player;
	if ( !isdefined( level.players ) )
		return undefined;
	for ( i = 0; i < level.players.size; i++ )
	{
		player = level.players[ i ];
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
