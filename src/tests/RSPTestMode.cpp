/**
 * @copyright 2026 - Max Bebök
 * @license MIT
 */
#include "../main.h"
#include "../framework/testGroup.h"
#include "../utils/rng.h"

#define SP_IMEM_TEST ((volatile uint32_t *)0xA4080004)

namespace
{
  // write:
  constexpr uint32_t START0 = 0b0000'001;
  constexpr uint32_t START1 = 0b0000'010;
  constexpr uint32_t CLEAR  = 0b0000'100;
  // read:
  constexpr uint32_t DONE   = 0b0000'100;
  constexpr uint32_t RESULT = 0b1111'000;

  void reset()
  {
    *SP_IMEM_TEST = 0;
    wait_ticks(1000);
  }
}

namespace Tests::RSPTestMode
{
  TestGroup create()
  {
    TestGroup group{"RSP Test-Mode - IMEM"};

    group.test("Read/Write", [](Assert &assert)
    {
      Draw::IVec2 pos{16,36};
      reset();

      for(uint32_t i=0; i<=0b111; ++i) 
      {
        uint32_t expected = i;
        if(expected & CLEAR) {
          expected &= ~CLEAR;
        } else {
          expected |= RESULT | DONE;
        }

        *SP_IMEM_TEST = i; 
        assert.equals(*SP_IMEM_TEST, expected, "Set+Read", pos); 
        pos.y += 10;
        reset();
      }
    });

    return group;
  }
}
