/* test_debugctl.c — the debug controls.
 *
 * R resets the stage, with a half-second cooldown so a held key does not
 * reset repeatedly. P freezes the game loop, and toggles on the press rather
 * than the hold.
 */
#include <stdio.h>
#include <string.h>

#include "../src/app/debugctl.h"
#include "../src/app/settings.h"
static int failures;
static void setkey(u8 *keys, int const k, int const on){
	if(on) {
		keys[k/8]|=(u8)(1u<<(k%8));
	} else {
		keys[k/8]&=(u8)~(1u<<(k%8));
	}
}
#define CHECK(c, ...) do { if(!(c)){printf("FAIL: ");printf(__VA_ARGS__);printf("\n");failures++;} } while(0)
int main(void){
  u8 keys[BUST_KEY_COUNT];
  bust_debug_ctl d; bust_debug_init(&d);
  bool paused=false;
  /* no key: nothing */
  memset(keys,0,sizeof(keys));
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_NONE,"no key does nothing");
  CHECK(!paused,"not paused");
  /* the pause key: toggles on the press */
  setkey(keys,BUST_DEBUG_KEY_PAUSE,1);
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_PAUSE,"P pauses");
  CHECK(paused,"the pause is on");
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_NONE,"a held P does not re-toggle");
  setkey(keys,BUST_DEBUG_KEY_PAUSE,0);
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_NONE,"releasing P does nothing");
  setkey(keys,BUST_DEBUG_KEY_PAUSE,1);
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_PAUSE,"P again unpauses");
  CHECK(!paused,"the pause is off");
  /* the reset key: fires once, then the cooldown */
  memset(keys,0,sizeof(keys));
  setkey(keys,'r',1);
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_RESET,"R resets");
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_NONE,"a held R does not reset again");
  /* after the cooldown, a new press resets again */
  for (int i=0;i<25;i++) {
	bust_debug_poll(&d,keys,256,&paused);
}
  setkey(keys,'r',0); bust_debug_poll(&d,keys,256,&paused);
  setkey(keys,'r',1);
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_RESET,"R resets again after the cooldown");
  /* the pause changed elsewhere (the console resumed): the next press pauses, it does not undo a stale pause of its own */
  memset(keys,0,sizeof(keys)); bust_debug_poll(&d,keys,256,&paused);
  setkey(keys,BUST_DEBUG_KEY_PAUSE,1); bust_debug_poll(&d,keys,256,&paused);
  setkey(keys,BUST_DEBUG_KEY_PAUSE,0); bust_debug_poll(&d,keys,256,&paused);
  CHECK(paused,"paused before the console resumes");
  paused=false;
  setkey(keys,BUST_DEBUG_KEY_PAUSE,1);
  CHECK(bust_debug_poll(&d,keys,256,&paused)==BUST_DEBUG_PAUSE && paused,"the next press pauses after a resume elsewhere");
  printf("%s\n", failures?"FAILURES":"OK");
  return failures?1:0;
}
