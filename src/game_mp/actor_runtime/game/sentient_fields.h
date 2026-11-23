#pragma once
#include "enthandle.h"

enum sentient_fieldtype_t : __int32 { SF_INT=0, SF_SHORT=1, SF_BYTE=2, SF_FLOAT=3, SF_LSTRING=4, SF_STRING=5, SF_VECTOR=6, SF_ENTITY=7, SF_ENTHANDLE=8, SF_ACTOR=9, SF_SENTIENT=10, SF_SENTIENTHANDLE=11, SF_CLIENT=12, SF_PATHNODE=13, SF_ACTORGROUP=14, SF_VECTORHACK=15, SF_OBJECT=16, SF_MODEL=17, SF_BITFLAG=18 };

struct sentient_fields_s // sizeof=0x18
{                                       // XREF: .rdata:fields_2/r
    const char *name;
    int ofs;
    int size[1];
    sentient_fieldtype_t type;
    void (__cdecl *setter)(sentient_s *, const sentient_fields_s *);
    void (__cdecl *getter)(sentient_s *, const sentient_fields_s *);
};

void __cdecl SentientScr_ReadOnly(sentient_s *pSelf, const sentient_fields_s *pField);
void __cdecl SentientScr_SetAttacker(sentient_s *pSelf, const sentient_fields_s *pField);
void __cdecl SentientScr_GetPathNode(sentient_s *pSelf, const sentient_fields_s *pField);
void __cdecl SentientScr_GetPrevPathNode(sentient_s *pSelf, const sentient_fields_s *pField);
void __cdecl SentientScr_SetTeam(sentient_s *pSelf, const sentient_fields_s *pField);
void __cdecl SentientScr_GetTeam(sentient_s *pSelf, const sentient_fields_s *pField);
void __cdecl GScr_AddFieldsForSentient();
void __cdecl Scr_SetSentientField(sentient_s *sentient, unsigned int offset);
void __cdecl Scr_GetSentientField(sentient_s *sentient, unsigned int offset);
