// The BUSY line check (src/helpers/radiolib/SX126xReset.h) on a good line and on broken ones.
#include <gtest/gtest.h>

#include "helpers/radiolib/SX126xReset.h"

class Busy : public ::testing::Test {
protected:
  SX126x r;
  void SetUp() override {
    g_us = g_busy_until = 0;
    g_stall_us = 0;
    g_line = LINE_GOOD;
    g_lost = 0;
    sx126xSetBusyDead(false);
  }
};

TEST_F(Busy, GoodLineStaysGoodAfterEveryReset) {
  sx126xCheckBusy(&r);
  EXPECT_FALSE(sx126xBusyDead());
  for (int i = 0; i < 3; i++) {
    sx126xResetAGC(&r, true);
    EXPECT_FALSE(sx126xBusyDead());
  }
  EXPECT_EQ(g_lost, 0);
}

TEST_F(Busy, DeadLineIsFoundAndWaitedOutByTheClock) {
  g_line = LINE_LOW;
  sx126xCheckBusy(&r);
  EXPECT_TRUE(sx126xBusyDead());
  EXPECT_EQ(g_lost, 0);
  sx126xResetAGC(&r, true);
  EXPECT_TRUE(sx126xBusyDead());
  EXPECT_EQ(g_lost, 0);
}

TEST_F(Busy, LineThatBreaksLaterAndComesBack) {
  sx126xCheckBusy(&r);
  g_line = LINE_LOW;
  sx126xResetAGC(&r, true);
  EXPECT_TRUE(sx126xBusyDead());
  EXPECT_EQ(g_lost, 0);
  g_line = LINE_GOOD;
  sx126xResetAGC(&r, true);
  EXPECT_FALSE(sx126xBusyDead());
}

TEST_F(Busy, LineStuckHighDoesNotWork) {
  g_line = LINE_HIGH;
  EXPECT_EQ(sx126xBusyUs(&r), 0u);
}

TEST_F(Busy, LongInterruptIsNotADeadLine) {
  g_stall_us = 6000;   // longer than the calibration
  EXPECT_GT(sx126xBusyUs(&r), 1000u);
}

TEST_F(Busy, JumpToAnotherBandWithADeadLine) {
  g_line = LINE_LOW;
  sx126xCheckBusy(&r);
  sx126xBeforeFrequency(&r, 433.875f);
  r.setFrequency(433.875f);
  EXPECT_FLOAT_EQ(r.set_freq, 433.875f);
  EXPECT_EQ(g_lost, 0);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
