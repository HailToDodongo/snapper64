/**
* @copyright 2025 - Max Bebök
* @license MIT
*/
#include "../main.h"
#include "../framework/testGroup.h"
#include "../utils/rng.h"

#define C0_READ(idx) ({ \
  uint32_t x; \
  asm volatile("mfc0 %0,$" #idx:"=r"(x)); \
  x; \
})

#define C0_WRITE(idx, val) asm volatile("mtc0 %0,$" #idx "; nop; nop"::"r"(val))

namespace
{
}

namespace Tests::RegMasking
{
  TestGroup create()
  {
    TestGroup group{"Register Masking"};

    #define C0_TEST(idx, expected, name) \
      C0_WRITE(idx, 0); \
      C0_WRITE(idx, forceZero ? 0 : 0xFFFF'FFFF); \
      MEMORY_BARRIER(); \
      assert.equals(C0_READ(idx), forceZero ? 0 : expected, name, pos); \
      MEMORY_BARRIER(); \
      C0_WRITE(idx, 0); \
      pos.y += 10;


    #define VI_TEST(reg, expected, name) {\
      auto val = forceZero ? 0 : 0xFFFF'FFFF; \
      volatile uint32_t* ptr = ((volatile uint32_t*)(0xA4400000 + reg)); \
      *ptr = 0; \
      *ptr = val; \
      MEMORY_BARRIER(); \
      assert.equals(*ptr, val & expected, name, pos); \
      MEMORY_BARRIER(); \
      *ptr = 0; \
      pos.y += 10; \
    }
        
    for(int i=0; i<2; ++i) 
    {
      std::string name;

      name = std::string{"VI test - "} + (i == 0 ? "Full" : "Zero");
      group.test(name, [i](Assert& assert)
      {
        Draw::IVec2 pos{16,36};
        bool forceZero = i == 1;

        disable_interrupts();
        VI_TEST(0x38, 0x0000007F, "VI_TEST_ADDR  ");

        // actually read-only(?) also returns data without test mode
        // @TODO: extra test for this
        //VI_TEST(0x3C, 0x00000000, "VI_STAGED_DATA");
        enable_interrupts();
      });

      name = std::string{"COP0 valid - "} + (i == 0 ? "Full" : "Zero");
      group.test(name, [i](Assert& assert)
      {
        Draw::IVec2 pos{16,36};
        bool forceZero = i == 1;

        disable_interrupts();

        C0_TEST(0,  0x8000003F, "Index   ");
        // C0_TEST(1, 0x00000000, "Random"); well it's random
        C0_TEST(2,  0x3FFFFFFF, "EntryLo0");
        C0_TEST(3,  0x3FFFFFFF, "EntryLo1");
        C0_TEST(5,  0x01FFE000, "PageMask");
        C0_TEST(6,  0x0000003F, "Wired   ");
        C0_TEST(10, 0xFFFFE0FF, "EntryHi ");
        C0_TEST(11, 0xFFFFFFFF, "Compare ");
        C0_TEST(14, 0xFFFFFFFF, "EPC     ");
        C0_TEST(17, 0xFFFFFFFF, "LLAddr  ");

        C0_TEST(18, 0xFFFFFFFB, "WatchLo ");
        C0_TEST(19, 0x0000000F, "WatchHi ");

        // C0_TEST(20, 0x00000000, "XContext"); // seems unstable?

        C0_TEST(26, 0x000000FF, "PErr    ");
        C0_TEST(27, 0x00000000, "CacheErr");

        C0_TEST(28, 0xFFFFFFFF, "TagLo   ");
        C0_TEST(29, 0x00000000, "TagHi   ");

        C0_TEST(30, 0xFFFFFFFF, "ErrorEPC");

        enable_interrupts();
      });

      name = std::string{"COP0 reserved - "} + (i == 0 ? "Full" : "Zero");
      group.test(name, [i](Assert& assert)
      {
        Draw::IVec2 pos{16,36};
        bool forceZero = i == 1;

        disable_interrupts();

        C0_TEST(7,  0xFFFFFFFF, "Reserved 07");
        C0_TEST(21, 0xFFFFFFFF, "Reserved 21");
        C0_TEST(22, 0xFFFFFFFF, "Reserved 22");
        C0_TEST(23, 0xFFFFFFFF, "Reserved 23");
        C0_TEST(24, 0xFFFFFFFF, "Reserved 24");
        C0_TEST(25, 0xFFFFFFFF, "Reserved 25");
        C0_TEST(31, 0xFFFFFFFF, "Reserved 31");

        enable_interrupts();
      });
    }

    return group;
  }
}
