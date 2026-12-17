// Native bridge for the ordinary IW3 multiplayer Bot Warfare lifecycle.
// The upstream controller remains the sole bot lifecycle and input owner.
#include maps\mp\bots\_bot;

jsg_mp_init()
{
	if ( isdefined( level.jsgIW3BotWarfareStarted ) )
		return;
	level.jsgIW3BotWarfareStarted = true;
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
	println( "IW3 Bot Warfare native bridge registered; starting the shared multiplayer controller." );
	maps\mp\bots\_bot::init();
}

native_printconsole( text ) { println( text ); }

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
native_botmoveto( where ) { /* Movement remains driven through botmovement. */ }
native_botmeleeparams( yaw, distance ) { /* Native melee uses ordinary player input. */ }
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
