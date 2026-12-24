#pragma once

#include <MeshCore.h>
#include <helpers/ContactInfo.h>
#include <helpers/ChannelDetails.h>

class MeshEventListener {
public:
    virtual void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) = 0;
    virtual void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) = 0;
    virtual void onQueueSizeChanged(int msgcount) = 0;
    virtual void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) { }
    virtual void onControlDataRecv(const mesh::Packet* pkt) { }
    virtual void onChannelDataRecv(mesh::Packet *pkt, const mesh::GroupChannel &channel, uint16_t data_type,
                                    const uint8_t *data, size_t data_len) { }
    virtual void onACKRecv(uint32_t ack_crc) { }
    virtual uint8_t onUnhandledRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                                        uint8_t len, uint8_t *reply) { return 0; /* unknown request type */ }
    virtual bool onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) { return false; /* not handled */ }
    virtual void onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                            const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) { }
    virtual void onRawDataRecv(mesh::Packet *pkt) { }
    // BACK_ADVERT: direct messages a repeater's mailbox handed over after our "I'm back" advert
    virtual void onMailboxDelivered(int count) { }
    // power save: millis of the last button press or turn (0 = none yet)
    virtual unsigned long lastUserInput() const { return 0; }
    // deep sleep began (radio and Bluetooth off: a UI turns its display off) or ended (a button woke it)
    virtual void onDeepSleep(bool sleeping) { }
    // the phone app turned transmit on or off ('tx on|off' companion CLI): a UI answers its antenna question with it
    virtual void onTransmitSet(bool on) { }
    // an app's send was refused because TX is off: a UI can show why (its antenna question)
    virtual void onTransmitRefused() { }
    // every RX/TX LoRa packet, for the on-device traffic log
    virtual void onPacketLogged(const mesh::Packet* pkt, bool tx, int8_t rssi, int8_t snr4) { }
    // CMD_UI_FRAME: something the phone app has for the device's own interface (our fork). A reply goes to out
    // (at most MAX_FRAME_SIZE - 1 bytes) and its length is returned; 0 = this interface knows nothing of it
    virtual int onAppFrame(const uint8_t* data, size_t len, uint8_t* out) { return 0; }
    // a flash save (prefs, contacts, channels) failed, e.g. storage full
    virtual void onStorageFull() { }
    virtual ~MeshEventListener() { }
};
