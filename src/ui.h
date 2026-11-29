// The screens (bank BANK_UI). A constant (string) of this bank must be copied into RAM before it is
// handed to a function of another bank.
#pragma once
#include "bank.h"

void ui_main(void) BANKED;
