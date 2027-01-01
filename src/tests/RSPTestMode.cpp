/**
 * @copyright 2026 - Max Bebök
 * @license MIT
 */
#include "../main.h"
#include "../framework/testGroup.h"
#include "../utils/rng.h"

#define SP_IMEM_TEST ((volatile uint32_t *)0xA4080004)

#define RCP_TICKS_TO_US(ticks) (((ticks) * 1000000ULL) / RCP_FREQUENCY)
#define RCP_US_TO_TICKS(us) (((us) * (uint64_t)RCP_FREQUENCY) / 1000000ULL)
#define RCP_MS_TO_TICKS(us) (((us*1000) * (uint64_t)RCP_FREQUENCY) / 1000000ULL)

namespace
{
  constexpr uint32_t IMEM_BYTES = 4096;
  constexpr uint32_t IMEM_WORDS = IMEM_BYTES / 4;

  struct ImemBIST
  {
    // reg write:
    static constexpr uint32_t CHECK = 0b0000'001;
    static constexpr uint32_t GO    = 0b0000'010;
    static constexpr uint32_t CLEAR = 0b0000'100;
    // reg read:
    static constexpr uint32_t DONE  = 0b0000'100;
    static constexpr uint32_t FAIL  = 0b1111'000;

    static constexpr uint32_t WRITE_MASK = (CHECK | GO);

    static constexpr uint64_t CYCLES_ZERO  = IMEM_BYTES * 2; // ~131us
    static constexpr uint64_t CYCLES_CHECK = CYCLES_ZERO + (CYCLES_ZERO * 3); // ~524us
    static constexpr uint64_t CYCLES_GO    = CYCLES_ZERO + (CYCLES_ZERO * 29); // ~3932us

    private:

    uint32_t reg{};
    int32_t pendingTime{};
    uint32_t currCheck = {};

    void start(uint32_t check) {
      currCheck = check;
      pendingTime = check == GO ? CYCLES_GO : CYCLES_CHECK;
    }

    public:

    void reset()
    {
      // wait for any ongoing run + start a real one to reset fail bits
      MEMORY_BARRIER();
      wait_ms(4);
      *SP_IMEM_TEST = CLEAR | GO;
      wait_ms(4);
      *SP_IMEM_TEST = CLEAR;
      wait_ms(1);
      MEMORY_BARRIER();
    }

    uint32_t read() 
    {
      return reg;
    }

    void write(uint32_t val)
    {
      bool wasFailed = reg & FAIL;
      reg = (reg & ~WRITE_MASK) | (val & WRITE_MASK);

      if(val & CLEAR)reg &= ~FAIL;
      if(val != 0)reg &= ~DONE;
      
      if(val &    GO)start(GO);
      if(val & CHECK)start(CHECK);
      if(wasFailed)start(CHECK);
    }

    void update(int32_t cycles)
    {
      if(!currCheck)return;

      pendingTime -= cycles;
      if(pendingTime <= 0)
      {
        reg |= DONE;
        if(currCheck == CHECK)reg |= FAIL;
        if(currCheck ==    GO)reg &= ~FAIL;
        currCheck = 0;
      }
    }

  };

  void clearSPMem()
  {
    RNG::setSeed(0x12345);
    for(uint32_t i=0; i<IMEM_WORDS; ++i) {
      SP_IMEM[i] = RNG::randU32();
      SP_DMEM[i] = RNG::randU32();
    }
  }

  uint32_t awaitDone(uint32_t startTime)
  {
    uint32_t ticksTotal = 0;
    for(;;) {
      ticksTotal = C0_COUNT() - startTime;
      if(*SP_IMEM_TEST & ImemBIST::DONE)return ticksTotal;
      if(ticksTotal > TICKS_FROM_MS(100))return 0;
    }
  }
  
  uint32_t awaitDone() { 
    return awaitDone(C0_COUNT());
  }

  inline uint32_t writeRead(volatile uint32_t *addr, uint32_t value)
  {
    uint32_t res;
    asm volatile(
      ".set push\n"
      ".set noreorder\n"
      ".balign 32\n"
        "sw %[val], 0(%[addr])\n"
        "lw %[res], 0(%[addr])\n"
      ".set pop\n"
      : [res] "=&r"(res)
      : [val] "r"(value), [addr] "r"(addr)
      : "memory"
    );
    return res;
  }

  inline void sweepTest(std::function<void(ImemBIST&, Draw::IVec2&, uint32_t)> func) 
  {
    Draw::IVec2 pos{16,34};
    disable_interrupts();
      
    for(uint32_t i=0; i<=0b111; ++i) 
    {
      ImemBIST bist{};
      bist.reset();

      func(bist, pos, i);
      pos.y += 9;
    }
    enable_interrupts();
  }
}

namespace Tests::RSPTestMode
{
  TestGroup create()
  {
    TestGroup group{"RSP IMEM BIST"};

    group.test("Read/Write", [](Assert &assert)
    {
      sweepTest([&](ImemBIST& bist, Draw::IVec2& pos, uint32_t i)
      {
        assert.equals(*SP_IMEM_TEST, bist.read(), "Initial   ", pos); 
        pos.y += 9;

        // an immediate read+write has not enough time to set any flags
        uint32_t actual = writeRead(SP_IMEM_TEST, i);
        bist.write(i);
        bist.update(1);
        
        assert.equals(actual, bist.read(), "Set+Read " + std::to_string(i), pos); 
      });
    });

    for(uint32_t clearVal : {(uint32_t)0, ImemBIST::CLEAR}) 
    {
      group.test("Read/Write Clear "+std::to_string(clearVal), [clearVal](Assert &assert)
      {
        sweepTest([&](ImemBIST& bist, Draw::IVec2& pos, uint32_t i)
        {
          assert.equals(*SP_IMEM_TEST, bist.read(), "Initial   ", pos); 
          pos.y += 9;

          // an immediate read+write+clear has not enough time to set any flags
          // and it fully resets the reg to zero
          MEMORY_BARRIER();
          *SP_IMEM_TEST = i;
          uint32_t actual = writeRead(SP_IMEM_TEST, clearVal);

          bist.write(i);
          bist.update(1);
          bist.write(clearVal);
          bist.update(1);
          
          assert.equals(actual, bist.read(), "Set+Read " + std::to_string(i), pos); 
        });
      });
    }

    group.test("Read/Write Wait", [](Assert &assert)
    {
      sweepTest([&](ImemBIST& bist, Draw::IVec2& pos, uint32_t i)
      {
        assert.equals(*SP_IMEM_TEST, bist.read(), "Initial   ", pos); 
        pos.y += 9;

        // waiting for long enough gives back results
        *SP_IMEM_TEST = i;
        wait_ms(5);

        bist.write(i);
        bist.update(RCP_MS_TO_TICKS(5));

        uint32_t actual = *SP_IMEM_TEST;
        assert.equals(actual, bist.read(), "Set+Read " + std::to_string(i), pos); 
      });
    });

    for(uint32_t clearVal : {(uint32_t)0, ImemBIST::CLEAR}) 
    {
      group.test("Read/Write Wait Clear "+std::to_string(clearVal), [clearVal](Assert &assert)
      {
        sweepTest([&](ImemBIST& bist, Draw::IVec2& pos, uint32_t i)
        {
          // waiting for long enough gives back results...
          *SP_IMEM_TEST = i;
          wait_ms(5);

          bist.write(i);
          bist.update(RCP_MS_TO_TICKS(5));

          uint32_t actual = *SP_IMEM_TEST;
          assert.equals(actual, bist.read(), "Set " + std::to_string(i), pos); 
          pos.y += 8;

          // ...then attempt to clear it directly after...
          actual = writeRead(SP_IMEM_TEST, clearVal);
          bist.write(clearVal);
          bist.update(1);

          assert.equals(actual, bist.read(), "Clear", pos); 
          pos.y += 8;

          // ...then wait long enough once more
          wait_ms(4);
          bist.update(RCP_MS_TO_TICKS(4));

          actual = *SP_IMEM_TEST;
          assert.equals(actual, bist.read(), "Wait ", pos);
        });
      });
    }

    group.test("Test-Time (CHECK)", [](Assert &assert)
    {
      Draw::IVec2 pos{16,36};
      disable_interrupts();
      
      ImemBIST bist{};
      bist.reset();
    
      *SP_IMEM_TEST = ImemBIST::CLEAR;
      *SP_IMEM_TEST = ImemBIST::CHECK;
      uint32_t ticks = awaitDone();
      uint32_t timeUs = TICKS_TO_US(ticks);

      assert.isTrue(ticks != 0, "No Timeout", pos); pos.y += 10;
      
      uint32_t expected = RCP_TICKS_TO_US(ImemBIST::CYCLES_CHECK);
      assert.range(timeUs, expected-20, expected+20, "Time", pos); pos.y += 10;
      pos.y += 10;

      enable_interrupts();
    });

    group.test("Mid-Test Restart", [](Assert &assert)
    {
      Draw::IVec2 pos{16,36};
      disable_interrupts();
      
      ImemBIST bist{};
      bist.reset();
    
      // start GO test...
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::GO;

      uint32_t startTime = C0_COUNT();
      // ...wait some time and then start a different test...
      wait_ticks(TICKS_FROM_US(100));
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::GO;

      wait_ticks(TICKS_FROM_US(100));
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::GO;

      uint32_t ticks = awaitDone(startTime);
      uint32_t timeUs = TICKS_TO_US(ticks);

      assert.isTrue(ticks != 0, "No Timeout", pos); pos.y += 10;

      // ...it should now have ignored the set and keep the test going
      uint32_t expected = RCP_TICKS_TO_US(ImemBIST::CYCLES_GO);
      assert.range(timeUs, expected-20, expected+20, "Time", pos); pos.y += 10;

      enable_interrupts();
    });

    group.test("Mid-Test Change", [](Assert &assert)
    {
      Draw::IVec2 pos{16,36};
      disable_interrupts();
      
      ImemBIST bist{};
      bist.reset();
    
      // start GO test...
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::GO;

      uint32_t startTime = C0_COUNT();
      // ...wait some time and then start a different test...
      wait_ticks(TICKS_FROM_US(100));
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::CHECK;

      wait_ticks(TICKS_FROM_US(100));
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::CHECK;

      uint32_t ticks = awaitDone(startTime);
      uint32_t timeUs = TICKS_TO_US(ticks);

      assert.isTrue(ticks != 0, "No Timeout", pos); pos.y += 10;

      // ...it should now started and finishes the new check + the time of the partial run
      // the second time got ignored since it was the same test again
      uint32_t expected = RCP_TICKS_TO_US(ImemBIST::CYCLES_CHECK) + 100;
      assert.range(timeUs, expected-20, expected+20, "Time", pos); pos.y += 10;

      enable_interrupts();
    });

    group.test("Test-Time (GO)", [](Assert &assert)
    {
      Draw::IVec2 pos{16,36};
      disable_interrupts();
      
      ImemBIST bist{};
      bist.reset();
    
      *SP_IMEM_TEST = ImemBIST::CLEAR;
      *SP_IMEM_TEST = ImemBIST::GO;
      uint32_t ticks = awaitDone();
      uint32_t timeUs = TICKS_TO_US(ticks);

      assert.isTrue(ticks != 0, "No Timeout", pos); pos.y += 10;
      uint32_t expected = RCP_TICKS_TO_US(ImemBIST::CYCLES_GO);
      assert.range(timeUs, expected-20, expected+20, "Time", pos); pos.y += 10;
      pos.y += 10;

      enable_interrupts();
    });

    group.test("IMEM Clear-Phase", [](Assert &assert)
    {
      Draw::IVec2 pos{16,36};
      disable_interrupts();
      ImemBIST bist{};
      bist.reset();

      clearSPMem();

      // sanity check
      uint32_t zeroCount = 0;
      for(uint32_t i=0; i<IMEM_WORDS; ++i) {
        zeroCount += (SP_IMEM[i] == 0) ? 1 : 0;
      }
      assert.isTrue(zeroCount == 0, "Initial State", pos); pos.y += 10;

      
      RNG::setSeed(0x12345);
      uint32_t zeroUs = RCP_TICKS_TO_US(ImemBIST::CYCLES_ZERO) - 20;
      C0_WRITE_COUNT(0);
      uint32_t ticksEnd = TICKS_FROM_US(zeroUs);

      // now start the test and directly sample random locations.
      // until we reach the end of the zero-clear phase all reads should be zero.
      // location also seems to not matter, we probably read values on the bus instead in that mode
      *SP_IMEM_TEST = ImemBIST::CLEAR | ImemBIST::GO;

      uint32_t sampleCount = 0;
      zeroCount = 0;
      uint32_t i = 0;
      while(C0_COUNT() < ticksEnd) {
        i = (i + 3) % IMEM_WORDS;
        zeroCount += (SP_IMEM[i] == 0) ? 1 : 0;
        ++sampleCount;
      }

      assert.isTrue(sampleCount > 200, "Enough samples", pos); pos.y += 10;
      assert.equals(zeroCount, sampleCount, "All Zero", pos); pos.y += 10;
      
      enable_interrupts();
    });

    for(auto&& [checkIdx, doWrites] : TestMatrix(2, 2))
    {
      uint32_t check = checkIdx == 0 ? ImemBIST::GO : ImemBIST::CHECK;

      std::string name = "Test-Phase ";
      name += check == ImemBIST::GO ? "(GO)" : "(CHECK)";
      if(doWrites)name += " + Writes";

      group.test(name, [check, doWrites](Assert &assert)
      {
        Draw::IVec2 pos{16,36};
        disable_interrupts();

        ImemBIST bist{};
        bist.reset();

        clearSPMem();

        // sanity check
        uint32_t zeroCount = 0;
        for(uint32_t i=0; i<IMEM_WORDS; ++i) {
          zeroCount += (SP_IMEM[i] == 0) ? 1 : 0;
        }
        assert.isTrue(zeroCount == 0, "Initial State", pos); pos.y += 10;
        
        // keep metrics of all 16bit values we ever saw
        RNG::setSeed(0x1234);
        uint16_t *samples = (uint16_t*)malloc(0x10000 * 2);
        memset(samples, 0, 0x10000 * 2);

        uint32_t nonMirrored = 0;
        
        // now start the clear & test phase that writes bit-patterns into IMEM.
        // this repeats over and over again, until after the full time is over all is FFFFFFFF.
        // while the patterns are in order, it's effectively random during sampling from the CPU.
        // so we can just do some statistics if we saw all patterns and enough by some arbitrary amount.
        for(int runs=0; runs<6; ++runs) 
        {
          bist.reset();

          C0_WRITE_COUNT(0);
          uint32_t timeout = TICKS_FROM_US(5000);

          *SP_IMEM_TEST = ImemBIST::CLEAR | check;
          MEMORY_BARRIER();
          wait_ticks(0x800); // wait long enough so the clear phase started

          uint32_t testWrites = doWrites ? 100 : 0;

          while(!(*SP_IMEM_TEST & ImemBIST::DONE))
          {
            uint32_t idx = RNG::randU32() & (IMEM_WORDS - 1);

            if(testWrites) {
              // a write to any location is ignored
              // only do this a few times otherwise we run into race-conditions with the done flag
              SP_IMEM[idx] = 0xDEADBEEF;
              --testWrites;
            }
            
            // read random location (should not matter much where)
            uint32_t val = SP_IMEM[idx];

            // all values are pairs of identical 16bit halves
            if((val >> 16) != (val & 0xFFFF)) {
              ++nonMirrored; // should never happen
              //assert.equals(val, 0, "non-16bit", pos); pos.y += 10;      
            }

            ++samples[val & 0xFFFF];

            // add some noise no not be in sync with the test every time to see all values
            wait_ticks(RNG::randU32() & 0xFF);

            if(C0_COUNT() > timeout)break;
          }
        }
      
        constexpr uint16_t PATTERN_CHECK[]{
          0x0000, 0x0001, 0x0003, 0x0007, 
          0x000F, 0x001F, 0x003F, 0x007F, 
          0x00FF, 0x01FF, 0x03FF, 0x07FF, 
          0x0FFF, 0x1FFF, 0x3FFF, 0x7FFF, 
          0xFFFF, 
        };

        constexpr uint16_t PATTERN_GO[]{
          0x0000, 0x0001, 0x0002, 0x0003, 0x0004, 0x0007, 
          0x0008, 0x000F, 0x0010, 0x001F, 0x0020, 0x003F, 
          0x0040, 0x007F, 0x0080, 0x00FF, 0x0100, 0x01FF, 
          0x0200, 0x03FF, 0x0400, 0x07FF, 0x0800, 0x0FFF, 
          0x1000, 0x1FFF, 0x2000, 0x3FFF, 0x4000, 0x7FFF, 
          0x8000, 0xBFFF, 0xC000, 0xDFFF, 0xE000, 0xEFFF, 
          0xF000, 0xF7FF, 0xF800, 0xFBFF, 0xFC00, 0xFDFF, 
          0xFE00, 0xFEFF, 0xFF00, 0xFF7F, 0xFF80, 0xFFBF, 
          0xFFC0, 0xFFDF, 0xFFE0, 0xFFEF, 0xFFF0, 0xFFF7, 
          0xFFF8, 0xFFFB, 0xFFFC, 0xFFFD, 0xFFFE, 0xFFFF,
        };

        const uint16_t *ptrPattern = (check == ImemBIST::GO) ? PATTERN_GO : PATTERN_CHECK;
        uint16_t patternLen = (check == ImemBIST::GO) ? sizeof(PATTERN_GO) : sizeof(PATTERN_CHECK);
        patternLen /= sizeof(uint16_t);

        // now check if all expected values did show up
        uint32_t correctCount = 0;
        uint32_t errorCount = 0;
        for(uint32_t p = 0; p<patternLen; ++p) {
          uint32_t val = ptrPattern[p];
          if(samples[val] != 0)++correctCount;
          samples[val] = 0;
        }

        // then if anything other then those showed up
        for(uint32_t i=0; i<=0xFFFF; ++i) {
          if(samples[i] != 0) {
            ++errorCount;
            if(errorCount < 10) {
              assert.equals(i, 0, "Wrong value", pos); pos.y += 10;      
            }
          }
        }

        assert.equals(nonMirrored, 0, "non-16bit", pos); pos.y += 10;
        assert.equals(correctCount, patternLen, "Patterns", pos); pos.y += 10;
        assert.equals(errorCount, 0, "Wrong values", pos); pos.y += 10;

        // now that everything is done the IMEM should be left wth all 0xFFFF
        correctCount = 0;
        for(uint32_t i=0; i<IMEM_WORDS; ++i) {
          correctCount += (SP_IMEM[i] == 0xFFFF'FFFF) ? 1 : 0;
        }

        assert.equals(correctCount, IMEM_WORDS, "IMEM is 0xFFFF", pos); pos.y += 10;

        // correct result in the register should also show
        // this also seems unchanged by any writes we may have attempted during the test run
        uint32_t testRes = *SP_IMEM_TEST;
        uint32_t expectedTestRes{};
        if(check == ImemBIST::GO) {
          expectedTestRes = ImemBIST::DONE | ImemBIST::GO;
        } else {
          expectedTestRes = ImemBIST::DONE | ImemBIST::CHECK | ImemBIST::FAIL;
        }
        assert.equals(testRes, expectedTestRes, "Result", pos); pos.y += 10;
        
        free(samples);
        enable_interrupts();
      });
    }

    return group;
  }
}
