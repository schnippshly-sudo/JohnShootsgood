#pragma once

struct actor_s;

void __cdecl G_InitActorProneInfo(actor_s *actor);
void __cdecl G_ActorEnterProne(actor_s *actor, unsigned int transitionTime);
void __cdecl G_ActorExitProne(actor_s *actor, unsigned int transitionTime);
