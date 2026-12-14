/*###########################################################
# Skip Memory Card Check
###########################################################*/
// Author: LittleCoaks
#include "Include/static/UnknownHomes_Static.h"
#include "Include/Symbols/dol.h"
#include "Include/Unknown/File_0x8004a328.h"

#define cardCheckDone VAR_ADDRESS(u8, ((u32)&cardCheck))

CGECKO(SkipMemoryCardCheck,
       .notes = "No memory card data is loaded.");
void SkipMemoryCardCheck(void)
{
    cardCheckDone = 1;
}
