"""PlatformIO pre-build script: fixes bugs in STM32duinoBLE 1.5.0.

1. Pairing. ATTClass::getPeerEncrptingConnectionHandle() returns
   ATT_MAX_PEERS + 1 (9) for "no peer is pairing", and HCI.cpp treats any
   handle above ATT_MAX_PEERS as that failure. The STM32WB controller hands out
   connection handles from 0x0801, so every real handle was taken for the
   failure: the watch never sent its public key and LE Secure Connections
   pairing stalled until the phone gave up. The sentinel becomes 0xFFFF, which
   is not a valid connection handle.

2. Large writes. Packets from the radio core are copied into a 128-byte
   buffer (BLE_MODULE_SHARED_MEM_BUFFER_SIZE) and anything that does not fit
   is silently dropped. The controller allows 251-byte packets, so the ATT MTU
   is 242 and a phone with data length extension sends a firmware chunk as one
   ~250-byte packet: it vanished, the write was never answered and the phone's
   firmware transfer timed out on the first chunk. Long protocol messages were
   at risk too. The buffer becomes 1024 bytes: several full packets.

3. Sending after a disconnect. HCIClass counts ACL packets the controller
   has not completed and sendAclPkt() polls, without a timeout, until one is
   free. A disconnect frees them all (the controller sends no "completed" for
   them), but the count was never reset, so a link lost with the buffers full
   made the next send spin until the watchdog reset the watch. Log downloads
   keep the buffers full. The count is now reset on disconnect, and
   aclBufferFree() lets the application skip a send instead of waiting.

4. Stale encryption state across connections. ATTClass::addConnection() left
   _peers[peerIndex].encryption untouched when reusing a peer slot, and
   ATTClass::disconnect() skipped clearing peer encryption, handles and CCCDs
   whenever HCI.disconnect() returned an error (and never cleared encryption
   at all). A subsequent unencrypted connection could therefore inherit
   ENCRYPTED_AES from an earlier peer. Both paths now reset encryption to
   PEER_ENCRYPTION::NO_ENCRYPTION, and disconnect() always clears local peer
   and CCCD state regardless of HCI.disconnect()'s return code.

5. Sending on a stalled link. The application checks aclBufferFree() before
   its own sends, but the library also sends from inside poll(): ATT read and
   write responses, MTU replies, pairing. With the controller's buffers full
   those spun in sendAclPkt() until the link's supervision timeout produced a
   disconnect, and Android uses up to 20 s: the watchdog reset the watch
   first (power log, 2026-12-01: PC in HCIClass::poll() called from
   sendAclPkt()). The wait now gives up after 2 s and drops the packet; the
   phone retries or drops the link. aclWaitTimeouts() counts the drops.

6. Lost "packet taken" acknowledgement. The transport sets acl_data_on only
   after it has handed an ACL packet to the radio core. If the core takes
   the packet before that line runs (an interrupt on this side is enough of
   a delay), its acknowledgement clears the flag first and the transport
   then sets it for good, so every later send waits 250 ms and is dropped.
   Found by reading, not seen on the watch: it was not the cause of the
   drops of 2026-12-03 (see 8). The flag is now set before the hand-over.

7. Stale packet count after a radio restart. Fix 3 resets the count of
   uncompleted ACL packets on a disconnect event, but BLE.end() resets the
   controller without one, so a restart with packets outstanding left the
   count behind. HCIClass::end() now clears it.

8. No way to tell a stuck packet from a busy link. acl_data_on only says a
   packet is in flight at this instant; during a long burst of sends it reads
   true on every look although each packet is taken at once. The transport
   now counts acknowledgements (acl_data_acks), so the application can see
   whether the radio core is still taking packets.

The library lives in .pio/libdeps (not in git), so the fixes are applied there
before each build. It is idempotent and fails the build if the library text
is not what it expects, for example after a version change.
"""
from pathlib import Path

Import("env")  # noqa: F821  (provided by PlatformIO)

EDITS = {
    "ATT.cpp": [
        ("  return ATT_MAX_PEERS + 1;\n}\n// Get the encryption state",
         "  return 0xFFFF;\n}\n// Get the encryption state", 1),
        ("  _peers[peerIndex].connectionHandle = handle;\n"
         "  _peers[peerIndex].role = role;\n"
         "  _peers[peerIndex].mtu = 23;\n"
         "  _peers[peerIndex].addressType = peerBdaddrType;",
         "  _peers[peerIndex].connectionHandle = handle;\n"
         "  _peers[peerIndex].role = role;\n"
         "  _peers[peerIndex].mtu = 23;\n"
         "  _peers[peerIndex].encryption = PEER_ENCRYPTION::NO_ENCRYPTION;\n"
         "  _peers[peerIndex].addressType = peerBdaddrType;", 1),
        ("    if (HCI.disconnect(_peers[i].connectionHandle) != 0) {\n"
         "      continue;\n"
         "    }\n",
         "    (void)HCI.disconnect(_peers[i].connectionHandle);\n", 1),
        ("    _peers[i].connectionHandle = 0xffff;\n"
         "    _peers[i].role = 0x00;\n"
         "    _peers[i].addressType = 0x00;\n"
         "    memset(_peers[i].address, 0x00, sizeof(_peers[i].address));\n"
         "    memset(_peers[i].resolvedAddress, 0x00, sizeof(_peers[i].resolvedAddress));\n"
         "    _peers[i].mtu = 23;",
         "    _peers[i].connectionHandle = 0xffff;\n"
         "    _peers[i].role = 0x00;\n"
         "    _peers[i].addressType = 0x00;\n"
         "    memset(_peers[i].address, 0x00, sizeof(_peers[i].address));\n"
         "    memset(_peers[i].resolvedAddress, 0x00, sizeof(_peers[i].resolvedAddress));\n"
         "    _peers[i].mtu = 23;\n"
         "    _peers[i].encryption = PEER_ENCRYPTION::NO_ENCRYPTION;", 1),
    ],
    "HCI.cpp": [("if(connectionHandle>ATT_MAX_PEERS){",
                 "if(connectionHandle==0xFFFF){", 2),
                ("    L2CAPSignaling.removeConnection(disconnComplete->handle, disconnComplete->reason);\n",
                 "    L2CAPSignaling.removeConnection(disconnComplete->handle, disconnComplete->reason);\n"
                 "    _pendingPkt = 0;  // patch_libraries.py: the controller freed them\n", 1),
                # See 5. in the docstring.
                ("  while (_pendingPkt >= _maxPkt) {\n"
                 "    poll();\n"
                 "  }\n",
                 "  // patch_libraries.py: give up rather than wait for ever.\n"
                 "  for (unsigned long start = millis(); _pendingPkt >= _maxPkt;) {\n"
                 "    if (millis() - start >= 2000UL) {\n"
                 "      ++_aclWaitTimeouts;\n"
                 "      return -1;\n"
                 "    }\n"
                 "    poll();\n"
                 "  }\n", 1),
                # See 7. in the docstring.
                ("void HCIClass::end()\n"
                 "{\n"
                 "  HCITransport.end();\n",
                 "void HCIClass::end()\n"
                 "{\n"
                 "  _pendingPkt = 0;  // patch_libraries.py: none survive a reset\n"
                 "  HCITransport.end();\n", 1)],
    "HCI.h": [("  virtual int sendAclPkt(uint16_t handle, uint8_t cid, uint8_t plen, void* data);\n",
               "  virtual int sendAclPkt(uint16_t handle, uint8_t cid, uint8_t plen, void* data);\n"
               "  // patch_libraries.py: sendAclPkt() would not have to wait.\n"
               "  bool aclBufferFree() const { return _pendingPkt < _maxPkt; }\n", 1),
              ("  bool aclBufferFree() const { return _pendingPkt < _maxPkt; }\n",
               "  bool aclBufferFree() const { return _pendingPkt < _maxPkt; }\n"
               "  // patch_libraries.py: sends dropped after waiting 2 s for a buffer.\n"
               "  unsigned long aclWaitTimeouts() const { return _aclWaitTimeouts; }\n"
               "  unsigned long _aclWaitTimeouts = 0;\n", 1)],
    # A previous ACL packet not taken by CPU2 made every send spin for 10 s,
    # long enough (twice) for the 20 s watchdog. Give up after 250 ms instead;
    # the application restarts Bluetooth if CPU2 stays silent.
    "HCISharedMemTransport.cpp": [
        ("  for (unsigned long start = millis(); (millis() - start) < BLE_IPCC_TIMEOUT;) {\n"
         "    /* Wait for 10sec max - if not return an error */\n"
         "    if (!acl_data_on) {",
         "  for (unsigned long start = millis(); (millis() - start) < 250;) {\n"
         "    /* Wait for 250 ms max - if not return an error */\n"
         "    if (!acl_data_on) {", 1),
        # See 8. in the docstring.
        ("volatile bool acl_data_on; /* true : sending ACL data in progress, false : send is possible */\n",
         "volatile bool acl_data_on; /* true : sending ACL data in progress, false : send is possible */\n"
         "volatile uint32_t acl_data_acks; /* patch_libraries.py: packets taken by CPU2 */\n", 1),
        ("   * - a local pool of buffer to store packets received from the stack\n"
         "   */\n"
         "  __disable_irq();\n"
         "  acl_data_on = false;\n",
         "   * - a local pool of buffer to store packets received from the stack\n"
         "   */\n"
         "  __disable_irq();\n"
         "  ++acl_data_acks;\n"
         "  acl_data_on = false;\n", 1),
        # See 6. in the docstring.
        ("        TL_BLE_SendAclData(NULL, 0); // unused parameters for now\n"
         "        __disable_irq();\n"
         "        acl_data_on = true; /* data being send */\n"
         "        __enable_irq();\n",
         "        // patch_libraries.py: set before the hand-over, so that the\n"
         "        // acknowledgement cannot arrive first and be overwritten.\n"
         "        __disable_irq();\n"
         "        acl_data_on = true; /* data being send */\n"
         "        __enable_irq();\n"
         "        TL_BLE_SendAclData(NULL, 0); // unused parameters for now\n", 1)],
    "STM32_WPAN/app_conf_default.h": [
        ("#define BLE_MODULE_SHARED_MEM_BUFFER_SIZE 128\n",
         "#define BLE_MODULE_SHARED_MEM_BUFFER_SIZE 1024\n", 1)],
}

utility = (Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env.subst("$PIOENV") /  # noqa: F821
           "STM32duinoBLE" / "src" / "utility")
if utility.is_dir():
    for name, edits in EDITS.items():
        path = utility / name
        text = path.read_bytes().decode("utf8")
        changed = False
        for old, new, count in edits:
            # Already applied. Some fixes only add lines, so their new text
            # still contains the old.
            if text.count(new) == count and (old in new or old not in text):
                continue
            if text.count(old) != count:
                raise SystemExit(
                    f"patch_libraries.py: {name} does not match STM32duinoBLE "
                    "1.5.0; check whether the fixes are still needed.")
            text = text.replace(old, new)
            changed = True
            print(f"patch_libraries.py: patched {name}")
        if changed:
            path.write_bytes(text.encode("utf8"))
