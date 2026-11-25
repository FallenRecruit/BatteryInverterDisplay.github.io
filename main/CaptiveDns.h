// CaptiveDns.h - in setup mode, answer every DNS name with the display's address
#pragma once

// Starts the responder task once. Only call while the setup access point is up.
bool captiveDnsStart();
