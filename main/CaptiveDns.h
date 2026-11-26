// CaptiveDns.h - in setup mode, answer every DNS name with the display's address
#pragma once

// Starts the responder task once, when the setup access point comes up. It only replies
// while setup mode is active.
bool captiveDnsStart();
