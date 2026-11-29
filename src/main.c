// The entry of crt0.s: the screens are in bank BANK_UI (ui.c).
#include "ui.h"

void main(void)
{
  ui_main();
}
