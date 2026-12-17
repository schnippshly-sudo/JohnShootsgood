#pragma once

struct usercmd_s;

void CL_InitGamepad();
void CL_GamepadFrontendFrame();
void CL_GamepadMove(int localClientNum, usercmd_s *cmd);
bool CL_GamepadAssignAvailableTo(int localClientNum, int requestedPad = -1);
