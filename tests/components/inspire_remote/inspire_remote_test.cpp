#include <gtest/gtest.h>

#include "common.h"

namespace esphome::inspire_remote::testing {

TEST(InspireRemoteProtocol, TransmitsTheExactWaveformForEveryCommand) {
  CapturingTransmitter transmitter;
  InspireRemote remote;
  remote.set_transmitter(&transmitter);
  for (uint8_t command : ALL_COMMANDS) {
    SCOPED_TRACE(command);
    remote.transmit_code(command);
    ASSERT_EQ(transmitter.frames.size(), 1u);
    EXPECT_EQ(transmitter.carrier_frequencies.back(), INSPIRE_REMOTE_IR_FREQUENCY);
    EXPECT_EQ(as_received(transmitter.frames.back()), make_transmission(command));
    transmitter.frames.clear();
    transmitter.carrier_frequencies.clear();
  }
}

TEST(InspireRemoteProtocol, AcceptsAllKnownCommandsWithATightTolerance) {
  for (uint8_t command : ALL_COMMANDS) {
    SCOPED_TRACE(command);
    InspireRemote remote;
    EXPECT_TRUE(receive(remote, make_transmission(command)));
    EXPECT_TRUE(receive(remote, as_received(make_transmission(command), true)));
  }
}

TEST(InspireRemoteProtocol, RejectsMalformedAndUnknownFrames) {
  InspireRemote remote;
  EXPECT_FALSE(receive(remote, {}));
  EXPECT_FALSE(receive(remote, make_transmission(INSPIRE_REMOTE_LIGHT, INSPIRE_REMOTE_FIXED + 1)));
  EXPECT_FALSE(receive(remote, make_transmission(INSPIRE_REMOTE_LIGHT, INSPIRE_REMOTE_FIXED, 0x01)));
  EXPECT_FALSE(receive(remote, make_transmission(INSPIRE_REMOTE_LIGHT, INSPIRE_REMOTE_FIXED, INSPIRE_REMOTE_HEADER1,
                                                 INSPIRE_REMOTE_HEADER2 + 1)));
  EXPECT_FALSE(receive(remote, make_transmission(0xFF)));

  auto wrong_mark = make_transmission(INSPIRE_REMOTE_LIGHT);
  wrong_mark[0] = INSPIRE_REMOTE_ZERO_MARK;
  EXPECT_FALSE(receive(remote, wrong_mark));

  auto wrong_space = make_transmission(INSPIRE_REMOTE_LIGHT);
  wrong_space[1] = -INSPIRE_REMOTE_ZERO_SPACE;
  EXPECT_FALSE(receive(remote, wrong_space));

  auto wrong_gap = make_transmission(INSPIRE_REMOTE_LIGHT);
  wrong_gap[23] = -INSPIRE_REMOTE_MESSAGE_SPACE;
  EXPECT_FALSE(receive(remote, wrong_gap));

  auto truncated = make_transmission(INSPIRE_REMOTE_LIGHT);
  truncated.resize(20);
  EXPECT_FALSE(receive(remote, truncated));
}

TEST(InspireRemoteProtocol, SuppressesOnlyRecentlyTransmittedCommands) {
  const auto waveform = make_transmission(INSPIRE_REMOTE_LIGHT);
  InspireRemote receiver;
  EXPECT_TRUE(receive(receiver, waveform));

  CapturingTransmitter transmitter;
  InspireRemote sender;
  sender.set_transmitter(&transmitter);
  sender.transmit_code(INSPIRE_REMOTE_LIGHT);
  EXPECT_FALSE(receive(sender, waveform));
  EXPECT_TRUE(receive(sender, make_transmission(INSPIRE_REMOTE_HIGH)));

  // Echoes from back-to-back transmissions must not be mistaken for physical-remote commands.
  sender.transmit_code(INSPIRE_REMOTE_OFF);
  EXPECT_FALSE(receive(sender, waveform));
  EXPECT_FALSE(receive(sender, make_transmission(INSPIRE_REMOTE_OFF)));
  EXPECT_TRUE(receive(sender, make_transmission(INSPIRE_REMOTE_MEDIUM)));
}

}  // namespace esphome::inspire_remote::testing
