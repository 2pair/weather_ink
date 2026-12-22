// Arduino WString shim: the project only uses F() and PROGMEM from it.
#pragma once

#define F(str) (str)

#ifndef PROGMEM
#define PROGMEM
#endif