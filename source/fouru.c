#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "fouru.h"
static FouruProgress progress;
#include <stdarg.h>
static bool trace_enabled;
static char frames[65536];
static size_t used;
static void fouru_debug(const char *fmt, ...)
{
    if (!trace_enabled || sizeof(frames)-used<256) return;
    va_list args;
    va_start(args,fmt);
    int count=vsnprintf(frames+used,sizeof(frames)-used,fmt,args);
    va_end(args);
    if (count>0 && (size_t)count<sizeof(frames)-used) used+=count;
}
static void fouru_note(const char *line) { fouru_debug("%s\n",line); }

static bool bulk_header, measuring;
static u64 begin_tick, success_tick;
static unsigned read_calls, idle_reads, confirmed_bytes, link_ack_offset;

static const u8 reset_packet[] = {0x10, 0x20, 0, 1, 1};
enum { DEVICE_NFC = 15, RESET_REPLY_SIZE = 7 };

static bool send_request(Handle service, const char *label, u32 *reply_meta)
{
    u32 *cmd = getThreadCommandBuffer();
    u32 request = cmd[0];
    Result rc = svcSendSyncRequest(service);
    u32 header = cmd[0], service_rc = cmd[1];
    if (reply_meta != NULL && R_SUCCEEDED(rc)) {
        reply_meta[0] = header;
        reply_meta[1] = cmd[2];
    }
    fouru_debug("%s header=%08lX\n", label, (unsigned long)request);
    fouru_debug("  ipc=%08lX", (unsigned long)(u32)rc);
    if (R_FAILED(rc)) {
        fouru_note("");
        return false;
    }
    fouru_debug(" reply=%08lX\n", (unsigned long)header);
    fouru_debug("  service=%08lX\n", (unsigned long)service_rc);
    return R_SUCCEEDED((Result)service_rc);
}

static bool read_bytes(Handle h, u8 *dst, unsigned size)
{
    if (measuring) ++read_calls;
    u32 *buffers = getThreadStaticBuffers();
    u32 saved[] = {buffers[0], buffers[1]};
    buffers[0] = IPC_Desc_StaticBuffer(size, 0);
    buffers[1] = (u32)dst;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(0x15, 2, 0);
    cmd[1] = DEVICE_NFC;
    cmd[2] = size;
    Result rc = svcSendSyncRequest(h);
    bool valid = R_SUCCEEDED(rc) && cmd[1] == 0 &&
        cmd[0] == IPC_MakeHeader(0x15, 1, 2) && cmd[2] == buffers[0];
    if (!valid) fouru_debug("RX error ipc=%08lX result=%08lX\n",
        (unsigned long)(u32)rc, (unsigned long)cmd[1]);
    memcpy(buffers, saved, sizeof(saved));
    return valid;
}

#include <stdlib.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
static u8 activation[255], activation_len, credits;
static bool pending_symm, sent_symm;
static void record_frame(const u8 *header, const u8 *data)
{
    if (!trace_enabled) return;
    // Reserve trace space for application traffic while the toy is idle.
    if (used>sizeof(frames)/2 && ((header[0]==0 && header[2]==2 && !data[0] && !data[1]) ||
        (header[0]==0x60 && header[1]==6))) return;
    if (sizeof(frames)-used < 16u + 3u*header[2]) return;
    used += sprintf(frames+used, "RX %02X %02X %02X", header[0],header[1],header[2]);
    for (unsigned j=0; j<header[2]; ++j) used += sprintf(frames+used," %02X",data[j]);
    frames[used++]='\n';
}

static u64 transfer_start;

static unsigned elapsed_ms(void)
{
    return (unsigned)((svcGetSystemTick()-transfer_start)*1000/SYSCLOCK_ARM11);
}

static void save_trace(FILE *f)
{
    fprintf(f,"\n===== 4U %llu =====\n",(unsigned long long)osGetTime());
    fwrite(frames,1,used,f);
    if (begin_tick && success_tick>=begin_tick)
        fprintf(f,"Item PUT: %u bytes, %llu ms, %u reads, %u idle reads\n",
                confirmed_bytes,(unsigned long long)((success_tick-begin_tick)*1000/SYSCLOCK_ARM11),
                read_calls,idle_reads);
    fflush(f);
}

static bool peer_llcp(void)
{
    size_t n=activation_len, pos=10u+activation[6];
    if (pos+2>n || activation[pos]!=n-pos-1 || activation[pos+1]!=n-pos-2 ||
        activation[pos+1]<17) return false;
    const u8 *atr=activation+pos+2;
    return (atr[13]&2) && !memcmp(atr+14,"Ffm",3);
}

static bool write_link_pdu(Handle h, bool connect)
{
    static const u8 symm[]={0x10,0,0,2,0,0};
    static const u8 request[]={0x10,0,0,2,0x11,0x20};
    const u8 *packet=connect ? request : symm;
    u32 *cmd=getThreadCommandBuffer();
    cmd[0]=IPC_MakeHeader(0x14,2,2);
    cmd[1]=DEVICE_NFC;
    cmd[2]=sizeof(symm);
    cmd[3]=IPC_Desc_StaticBuffer(sizeof(symm),1);
    cmd[4]=(u32)packet;
    return send_request(h,connect ? "TX CONNECT SAP4" : "TX SYMM",NULL);
}

// One SNEP PUT, with 128-byte fragments and a one-frame LLCP send window.
static const u8 handshake[] = {
#include "handshake.inc"
};
static const u8 *put_message=handshake;
static size_t put_size=sizeof(handshake);
static size_t offset;
static unsigned ns, nr, acknowledged;
static bool connected, continued, turn, complete, peer_connect;

static bool handshake_step(Handle h, const u8 *hdr, const u8 *p)
{
    unsigned len=hdr[2];
    if (hdr[0]==0 && hdr[1]==0 && len>=2) {
        turn=true;
        if (p[0]==0x81 && p[1]==0x84 && !connected) connected=true;
        else if (p[0]==0 && p[1]==0 && len==2) { /* Peer SYMM. */ }
        else if (len>=3 && p[0]==0x83 && (p[1]==0x44 || p[1]==0x04)) {
            acknowledged=p[2]&15;
            if (acknowledged==ns) {
                link_ack_offset=offset;
                if (measuring) confirmed_bytes=offset;
            }
            if (p[1]==0x04) {
                if ((p[2]>>4)!=nr || len!=9 || (p[3]>>4)!=1 ||
                    p[5] || p[6] || p[7] || p[8]) {
                    fouru_note("Unexpected SNEP frame; see log."); return true;
                }
                nr=(nr+1)&15;
                fouru_debug("SNEP response %02X\n",p[4]);
                if (p[4]==0x80 && offset && offset<put_size) continued=true;
                else if (p[4]==0x81 && offset==put_size) complete=true;
                else { fouru_note("PUT not confirmed."); return true; }
                if (complete && measuring) { success_tick=svcGetSystemTick(); measuring=false; }
            }
        } else if (put_message==handshake && len==2 && p[0]==0x11 && p[1]==0x20 && offset<put_size) {
            peer_connect=true;
            fouru_note("Peer initiated a reverse connection during partial handshake.");
            return true;
        } else { fouru_note("Other LLCP frame; see log."); return true; }
    }
    if (!turn || !credits) return false;
    u8 packet[135]={0x10,0,0,2,0,0};
    if (complete) {
        packet[3]=3; packet[4]=0x13; packet[5]=0x60; packet[6]=nr;
    } else if (offset<put_size && acknowledged==ns && (!offset || continued)) {
        size_t count=put_size-offset;
        if (count>128) count=128;
        packet[3]=3+count; packet[4]=0x13; packet[5]=0x20; packet[6]=(ns<<4)|nr;
        memcpy(packet+7,put_message+offset,count);
        offset+=count; ns=(ns+1)&15;
        fouru_debug("PUT %u/%u\n",(unsigned)offset,(unsigned)put_size);
    }
    unsigned size=4+packet[3];
    u32 *cmd=getThreadCommandBuffer();
    cmd[0]=IPC_MakeHeader(0x14,2,2); cmd[1]=DEVICE_NFC; cmd[2]=size;
    cmd[3]=IPC_Desc_StaticBuffer(size,1); cmd[4]=(u32)packet;
    if (put_message!=handshake && !begin_tick && packet[4]==0x13 && packet[5]==0x20) {
        begin_tick=svcGetSystemTick(); measuring=true;
    }
    if (!send_request(h,"TX LLCP",NULL)) return true;
    if (trace_enabled && sizeof(frames)-used>64) used+=sprintf(frames+used,"TX %02X %02X size=%u PUT=%u\n",packet[4],packet[5],size,(unsigned)offset);
    if (credits!=255) --credits;
    turn=false;
    if (complete) fouru_note(put_message==handshake ? "Handshake PUT accepted." : "Item PUT accepted.");
    return complete;
}

// Second activation: the toy opens a data link to our default SNEP server.
static bool return_phase, can_restart;
static unsigned remote_sap, next_rx, next_tx, total, received;
static u8 response[2048], outgoing[16];
static unsigned outgoing_len;
static bool accepted;
static bool success_submitted, success_ack;
static bool dm_written;
static bool cc_sent;

static bool return_step(Handle h,const u8 *header,const u8 *p)
{
    unsigned len=header[2];
    if (header[0]==0 && header[1]==0 && len>=2) {
        unsigned sap=p[1]&63, type=((p[0]&3)<<2)|(p[1]>>6);
        unsigned reply=0, body=0;
        if (success_submitted && type==13 && len==3 && (p[0]>>2)==4 &&
            sap==remote_sap && (p[2]&15)==next_tx) {
            success_ack=true;
            fouru_note("4U acknowledged SNEP success.");
        }
        if (dm_written && type==0 && len==2 && !p[0] && !p[1]) {
            fouru_note("Peer turn after DM.");
            return true;
        }
        if (success_submitted && type==5 && len==2 && (p[0]>>2)==4 && sap==remote_sap) {
            reply=7; // DM, reason 00: disconnect confirmed.
            body=1;
            outgoing[6]=0;
        } else
        if (type==4 && (p[0]>>2)==4 && !remote_sap) {
            remote_sap=sap;
            reply=6;
            fouru_note("4U connected to SAP4.");
        } else if (type==12 && (p[0]>>2)==4 && remote_sap && sap==remote_sap &&
                   len>=3 && (p[2]>>4)==next_rx) {
            unsigned start=3;
            if (!received) {
                if (len<9 || (p[3]>>4)!=1 || p[4]!=2) { fouru_note("Unexpected SNEP request."); return true; }
                u32 size=((u32)p[5]<<24)|((u32)p[6]<<16)|((u32)p[7]<<8)|p[8];
                if (!size || size>sizeof(response)) { fouru_note("Unexpected PUT size."); return true; }
                total=size;
                start=9;
            }
            if (len-start>total-received) { fouru_note("PUT overflow."); return true; }
            memcpy(response+received,p+start,len-start);
            bool first=received==0;
            received+=len-start;
            next_rx=(next_rx+1)&15;
            accepted=received==total;
            reply=(first || accepted)?12:13;
            outgoing[6]=next_rx;
            body=1;
            if (reply==12) {
                outgoing[6]|=next_tx<<4;
                next_tx=(next_tx+1)&15;
                outgoing[7]=0x10;
                outgoing[8]=accepted?0x81:0x80;
                memset(outgoing+9,0,4);
                body=7;
            }
            fouru_debug("4U PUT %u/%u\n",received,total);
        } else if (type!=0 && type!=13) { fouru_note("Other return frame; see log."); return true; }
        outgoing[4]=reply?(remote_sap<<2)|(reply>>2):0;
        outgoing[5]=reply?((reply&3)<<6)|4:0;
        outgoing_len=2+body;
    }
    if (!outgoing_len || !credits) return false;
    outgoing[0]=0x10;
    outgoing[3]=outgoing_len;
    u32 *cmd=getThreadCommandBuffer();
    unsigned size=4+outgoing_len;
    cmd[0]=IPC_MakeHeader(0x14,2,2); cmd[1]=DEVICE_NFC; cmd[2]=size;
    cmd[3]=IPC_Desc_StaticBuffer(size,1); cmd[4]=(u32)outgoing;
    if (!send_request(h,"TX server",NULL)) return true;
    if ((((outgoing[4]&3)<<2)|(outgoing[5]>>6))==6) cc_sent=true;
    if (trace_enabled && sizeof(frames)-used>72)
        used+=sprintf(frames+used,"TX return %02X %02X credit=%u tick=%llu\n",outgoing[4],outgoing[5],credits,(unsigned long long)svcGetSystemTick());
    if ((((outgoing[4]&3)<<2)|(outgoing[5]>>6))==7) {
        dm_written=true;
        fouru_note("4U DISC; DM sent.");
    }
    outgoing_len=0;
    if (credits!=255) --credits;
    if (accepted && !success_submitted && outgoing[8]==0x81 &&
        (((outgoing[4]&3)<<2)|(outgoing[5]>>6))==12) {
        success_submitted=true;
        fouru_note("Return PUT received; waiting for RR.");
    }
    return false;
}

static const u8 download_template[256]={[0]=84,[1]=65,[2]=77,[3]=65,[4]=71,[5]=79,[72]=190,[73]=6,[76]=8,[82]=124,[83]=104,[84]=72,[85]=151,[86]=117,[87]=166,[88]=78,[89]=153,[94]=16,[231]=1,[248]=2,[255]=1};
static const char item_mime[]="application/jp.co.bandai.tamagotchiapp";
static u8 *item_message;
static size_t item_size;
// A 4U resource appends TAMAGO data to a JPEG, sometimes with zero padding.
static long item_offset(FILE *f)
{
    if (fgetc(f)!=0xff || fgetc(f)!=0xd8) return -1;
    static const char tag[]="TAMAGO";
    u8 block[2048];
    long pos=2;
    int previous=0, matched=-1;
    size_t n;
    while ((n=fread(block,1,sizeof(block),f))!=0) {
        for (size_t i=0;i<n;++i,++pos) {
            int byte=block[i];
            if (previous==0xff && byte==0xd9) matched=0;
            else if (matched>=0 && byte==tag[matched]) {
                if (++matched==6) return pos-5;
            } else if (matched!=0 || byte!=0) matched=-1;
            previous=byte;
        }
    }
    return -1;
}

static int load_item(const char *path)
{
    FILE *f=fopen(path,"rb");
    if (!f) return -4;
    long start=item_offset(f);
    if (start<0) {
        int result=ferror(f) ? -4 : -1;
        fclose(f);
        return result;
    }
    if (fseek(f,0,SEEK_END)!=0) { fclose(f); return -4; }
    long end=ftell(f);
    if (end<start+6 || fseek(f,start,SEEK_SET)!=0) { fclose(f); return -4; }
    long n=end-start;
    if (n>65535-266) { fclose(f); return -5; }
    size_t total=266+n, payload=total+total%4, ndef=44+payload;
    item_size=6+ndef;
    item_message=calloc(1,item_size);
    if (!item_message) { fclose(f); return -6; }
    u8 envelope[]={0x10,2,0,ndef>>16,ndef>>8,ndef,0xc2,38,0,payload>>16,payload>>8,payload};
    memcpy(item_message,envelope,12);
    memcpy(item_message+12,item_mime,38);
    u8 *body=item_message+50;
    memcpy(body,download_template,256);
    body[72]=total; body[73]=total>>8; body[132]=1;
    u8 descriptor[]={3,0,0,0,1,0,n,n>>8};
    memcpy(body+256,descriptor,8);
    bool ok=fread(body+264,1,n,f)==(size_t)n;
    fclose(f);
    unsigned sum=0;
    for (size_t i=0;i<total-2;i++) sum+=body[i];
    body[total-2]=sum; body[total-1]=sum>>8;
    return ok ? 1 : -4;
}
static bool tama_record(const u8 *p,unsigned n)
{
    if (n<56 || p[0]!=0xc2 || p[1]!=38 || memcmp(p+6,item_mime,38)) return false;
    u32 size=((u32)p[2]<<24)|((u32)p[3]<<16)|((u32)p[4]<<8)|p[5];
    return size==n-44 && !memcmp(p+44,"TAMAGO",6);
}

static unsigned item_stage;
static const char *stage_label;
static bool discovery_started, cancelled;
const char *fouru_stage(void) { return stage_label; }

// Recover only the two complete, fixed frames observed without a normal prefix.
static bool match_byte(const u8 *pattern,unsigned length,unsigned *matched,u8 byte)
{
    *matched = byte==pattern[*matched] ? *matched+1 : (unsigned)(byte==pattern[0]);
    if (*matched!=length) return false;
    *matched=0;
    return true;
}
static bool receive_frame(Handle h, unsigned stage)
{
    static const char *const labels[]={"reset","init","map","config","discover","listen","link"};
    stage_label=labels[stage];
    unsigned ff = 0, matched = 0;
    u64 start_tick=svcGetSystemTick(), progress_tick=start_tick;
    size_t previous_progress=0;
    for (unsigned i=0; ; ++i) {
        if (stage==6) {
            size_t progress=return_phase ? received : link_ack_offset;
            u64 now=svcGetSystemTick();
            if (progress!=previous_progress) { previous_progress=progress; progress_tick=now; }
            if (now-progress_tick>8ULL*SYSCLOCK_ARM11 || now-start_tick>180ULL*SYSCLOCK_ARM11) {
                fouru_note("Transfer deadline."); break;
            }
        } else
        if (i >= (stage==5 ? 15000u : stage==0 ? 250u : 64u)) break;
        if (!progress(item_stage,confirmed_bytes,item_size)) { cancelled=true; return false; }
        u8 b = 0xA5;
        if (!read_bytes(h, &b, 1)) return false;
        static const u8 credit_notice[]={0x60,6,3,1,0,1};
        static const u8 config_ok[]={0x40,2,2,0,0};
        u8 header[3], data[255];
        if (b == 0x10) {
            matched=0;
            if (bulk_header && item_stage==3 && stage==6) {
                if (!read_bytes(h,header,sizeof(header))) return false;
            } else {
                for (unsigned j=0;j<sizeof(header);++j)
                    if (!read_bytes(h,header+j,1)) return false;
            }
            if (header[2] && !read_bytes(h,data,header[2])) return false;
        } else if (stage==5 && (matched || b==0x61)) {
            // Captured 4U activation with a damaged transport prefix. Only recover
            // its known header and size. The usual NFC-DEP and LLCP checks follow.
            static const u8 toy_activation[]={0x61,0x05,0x27};
            if (!match_byte(toy_activation,sizeof(toy_activation),&matched,b)) continue;
            memcpy(header,toy_activation,sizeof(header));
            if (!read_bytes(h,data,header[2])) return false;
            fouru_note("Recovered 4U activation header.");
        } else if ((stage==3 || stage==6) && b!=0xff) {
            const u8 *pattern=stage==3 ? config_ok : credit_notice;
            unsigned length=stage==3 ? sizeof(config_ok) : sizeof(credit_notice);
            if (!match_byte(pattern,length,&matched,b)) continue;
            memcpy(header,pattern,3);
            memcpy(data,pattern+3,length-3);
            fouru_note(stage==3 ? "Recovered CONFIG response." : "Recovered credit notice.");
        } else {
            matched=0;
            if (b==0xff) {
                ++ff;
                if (measuring) ++idle_reads;
            } else {
                fouru_debug("Byte %u = %02X\n",i+1,b);
                if (b==4) return false;
            }
            svcSleepThread(2000000LL);
            continue;
        }
        {
            record_frame(header,data);
            // During startup a notification can precede the command response.
            // Its payload has already been consumed, so keep waiting for the response.
            if (stage<=4 && (header[0]&0xe0)==0x60) continue;
            if (stage==5 && header[0]==0x61 && header[1]==5 && header[2]>=11) {
                memcpy(activation,data,header[2]);
                activation_len=header[2];
                credits=data[5];
            }
            if (stage==6) {
                if (header[0]==0x61 && header[1]==6) { fouru_note("Link deactivated."); return false; }
                if (header[0]==0x60 && header[1]==6 && header[2]>=1 &&
                    header[2]==1+2*data[0]) {
                    for (unsigned j=0;j<data[0];++j)
                        if (data[1+2*j]==0 && credits!=255) {
                            unsigned sum=credits+data[2+2*j];
                            credits=sum>254 ? 254 : sum;
                        }
                }
                if (return_phase) {
                    if (return_step(h,header,data)) return accepted;
                    continue;
                }
                if (connected || (sent_symm && header[0]==0 && header[1]==0 &&
                    header[2]>=2 && data[0]==0x81 && data[1]==0x84)) {
                    if (handshake_step(h,header,data)) return complete;
                    continue;
                }
                if (header[0]==0 && header[1]==0 && header[2]>=2) {
                    fouru_debug("Peer LLCP header %02X %02X\n",data[0],data[1]);
                    if (sent_symm && data[0]==0x81 && data[1]==0x84) {
                        fouru_note("SAP4 connection confirmed."); return true;
                    }
                    if (sent_symm && data[0]==0x81 && data[1]==0xC4 && header[2]>=3) {
                        fouru_debug("SAP4 DM reason=%02X\n",data[2]); return false;
                    }
                    if (header[2]!=2 || data[0] || data[1]) { fouru_note("First PDU logged."); return true; }
                    pending_symm=true;
                }
                if (pending_symm && credits) {
                    bool connect=false;
                    connect=!sent_symm;
                    if (!write_link_pdu(h,connect)) return false;
                    if (credits!=255) --credits;
                    sent_symm=true;
                    pending_symm=false;
                    if (trace_enabled && sizeof(frames)-used>24) used+=sprintf(frames+used,connect ? "TX CONNECT 11 20 OK\n" : "TX SYMM OK\n");
                }
                continue;
            }
            if ((stage == 3 && header[0]==0x40 && header[1]==2) ||
                (stage == 4 && header[0]==0x41 && header[1]==3)) {
                if (!header[2]) return false;
                fouru_debug("%s status=%02X\n", stage==3 ? "CONFIG" : "DISCOVER", data[0]);
                return data[0]==0;
            }
            if (stage == 5) {
                if (header[0]==0x61 && header[1]==5 && header[2]>=11) {
                    fouru_debug("IF=%02X protocol=%02X mode=%02X\n",data[1],data[2],data[3]);
                    fouru_note(data[1]==3 && data[2]==5 && data[3]==0x80 ?
                         "NFC-DEP A listen activated." : "Other activation.");
                    return true;
                }
                if (header[2]) fouru_debug("Event first byte=%02X\n",data[0]);
                continue;
            }
            if (stage == 2 && header[0] == 0x41 && header[1] == 0) {
                if (header[2] == 1) fouru_debug("MAP_RSP status=%02X\n", data[0]);
                else fouru_note("Unexpected MAP_RSP length.");
                return header[2]==1 && data[0]==0;
            }
            if (stage == 1 && header[0] == 0x40 && header[1] == 1) {
                for (unsigned j = 0; j < header[2]; ++j) {
                    fouru_debug("%02X ", data[j]);
                    if ((j+1)%12 == 0) fouru_note("");
                }
                fouru_note("");
                fouru_note(header[2] && data[0]==0 ? "INIT_RSP status OK." : "INIT_RSP error.");
                if (header[2] < 6 || data[0] || data[5] > header[2]-6) return false;
                return memchr(data+6, 3, data[5]) != NULL;
            }
            fouru_debug("Payload:");
            for (unsigned j=0; j<header[2] && j<12; ++j) fouru_debug(" %02X", data[j]);
            fouru_note("");
            if (header[0] == 0x60 && header[1] == 0) {
                fouru_note("CORE_RESET_NTF; continuing.");
                continue;
            }
            if (header[0] == 0x40 && header[1] == 0 &&
                header[2] == 1 && data[0] == 0) {
                fouru_note("Matched short RESET_RSP.");
                return false;
            }
            fouru_note(header[0]==0x40 && header[1]==0 && header[2]==3 &&
                 data[0]==0 && data[2]<=1 ? "Matched RESET_RSP." : "Other frame.");
            return stage == 0 && header[0]==0x40 && header[1]==0 &&
                header[2]==3 && data[0]==0 && data[1]==0x10 && data[2]<=1;
        }
    }
    fouru_debug("Window ended. FF count=%u\n", ff);
    return false;
}

static bool listen_command(Handle h, const u8 *packet, unsigned length, unsigned stage)
{
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(0x14, 2, 2);
    cmd[1] = DEVICE_NFC;
    cmd[2] = length;
    cmd[3] = IPC_Desc_StaticBuffer(length, 1);
    cmd[4] = (u32)packet;
    return send_request(h, "Listen command", NULL) && receive_frame(h, stage);
}

static void probe(Handle h)
{
    u32 *cmd = getThreadCommandBuffer();
    fouru_note("TX: 10 20 00 01 01");
    cmd[0] = IPC_MakeHeader(0x14, 2, 2);
    cmd[1] = DEVICE_NFC;
    cmd[2] = sizeof(reset_packet);
    cmd[3] = IPC_Desc_StaticBuffer(sizeof(reset_packet), 1);
    cmd[4] = (u32)reset_packet;
    if (!send_request(h, "WriteDeviceRaw", NULL)) return;

    if (receive_frame(h, false)) {
        static const u8 init_packet[] = {0x10, 0x20, 0x01, 0};
        fouru_note("TX CORE_INIT");
        cmd[0] = IPC_MakeHeader(0x14, 2, 2);
        cmd[1] = DEVICE_NFC;
        cmd[2] = sizeof(init_packet);
        cmd[3] = IPC_Desc_StaticBuffer(sizeof(init_packet), 1);
        cmd[4] = (u32)init_packet;
        if (!send_request(h, "Write INIT", NULL)) return;
        bool has_dep = receive_frame(h, 1);
        if (!has_dep) { fouru_note("MAP skipped."); return; }
        static const u8 map[] = {0x10,0x21,0x00,4,1,5,2,3};
        fouru_note("TX NFC-DEP listen map");
        cmd[0] = IPC_MakeHeader(0x14, 2, 2);
        cmd[1] = DEVICE_NFC;
        cmd[2] = sizeof(map);
        cmd[3] = IPC_Desc_StaticBuffer(sizeof(map), 1);
        cmd[4] = (u32)map;
        if (!send_request(h, "Write MAP", NULL) || !receive_frame(h, 2)) return;
        // LLCP magic, VERSION 1.1. Other parameters use LLCP defaults.
        static const u8 config[]={0x10,0x20,2,16,2,0x32,1,0x40,0x61,10,0x46,0x66,0x6D,1,1,0x11,3,2,0,0x11};
        static const u8 discover[] = {0x10,0x21,3,3,1,0x80,1};
        if (!listen_command(h, config, sizeof(config), 3)) return;
        discovery_started=true;
        if (!listen_command(h, discover, sizeof(discover), 4)) return;
        fouru_debug("Phase %u ready to listen at +%u ms\n",item_stage,elapsed_ms());
        if (receive_frame(h,5) && activation[1]==3 && activation[2]==5 &&
            activation[3]==0x80 && peer_llcp()) {
            fouru_debug("Phase %u peer confirmed at +%u ms\n",item_stage,elapsed_ms());
            receive_frame(h,6);
        } else fouru_note("Peer LLCP unconfirmed.");
    }
    return;
}
enum { NFC_ENABLE_MASK = 0x2000 };

static bool gpio_request(Handle h, unsigned id, u32 value, u32 *out)
{
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(id, out ? 1 : 2, 0);
    cmd[1] = out ? NFC_ENABLE_MASK : value;
    if (!out) cmd[2] = NFC_ENABLE_MASK;
    Result rc = svcSendSyncRequest(h);
    if (R_SUCCEEDED(rc)) rc = (Result)cmd[1];
    if (R_FAILED(rc)) {
        fouru_debug("GPIO cmd %u failed %08lX\n", id, (unsigned long)(u32)rc);
        return false;
    }
    if (out) *out = cmd[2] & NFC_ENABLE_MASK;
    return true;
}

static void enable_probe(Handle i2c)
{
    stage_label="gpio";
    can_restart=false;
    Handle gpio;
    srvSetBlockingPolicy(true);
    Result rc = srvGetServiceHandle(&gpio, "gpio:NFC");
    srvSetBlockingPolicy(false);
    if (R_FAILED(rc)) {
        fouru_debug("GPIO open failed %08lX\n", (unsigned long)(u32)rc);
        return;
    }
    u32 direction, level;
    if (!gpio_request(gpio, 1, 0, &direction) ||
        !gpio_request(gpio, 7, 0, &level)) goto done;
    fouru_debug("GPIO dir=%04lX level=%04lX\n", (unsigned long)direction, (unsigned long)level);
    if (!direction || level) {
        fouru_note("Initial state differs. Test skipped.");
        goto done;
    }
    if (gpio_request(gpio, 8, NFC_ENABLE_MASK, NULL)) {
        svcSleepThread(50000000LL);
        u32 observed;
        if (gpio_request(gpio, 7, 0, &observed)) {
            fouru_debug("After enable=%04lX\n", (unsigned long)observed);
            probe(i2c);
        }
    }
    u32 final_level;
    bool restored = gpio_request(gpio, 8, level, NULL) &&
        gpio_request(gpio, 7, 0, &final_level) && final_level == level;
    can_restart=restored;
    fouru_note(restored ? "GPIO restored." : "Restore unconfirmed. Power off.");
done:
    svcCloseHandle(gpio);
}


int fouru_send(const char *path, bool bulk, FILE *log, FouruProgress callback)
{
    transfer_start=svcGetSystemTick();
    trace_enabled=log!=NULL; peer_connect=false; progress=callback;
    bulk_header=bulk;
    used=0; begin_tick=success_tick=0; measuring=false;
    read_calls=idle_reads=confirmed_bytes=link_ack_offset=0;
    sent_symm=pending_symm=return_phase=can_restart=false;
    success_submitted=success_ack=dm_written=cc_sent=accepted=false;
    remote_sap=next_rx=next_tx=total=received=outgoing_len=0;
    connected=continued=turn=complete=false;
    offset=ns=nr=acknowledged=item_stage=0;
    put_message=handshake; put_size=sizeof(handshake);
    fouru_debug("File %s, header=%s\n",path,bulk ? "3" : "1");
    int loaded=load_item(path);
    if (loaded!=1) {
        fouru_debug("File error %d\n",loaded);
        if (log) save_trace(log);
        free(item_message); item_message=NULL;
        return loaded;
    }
    stage_label="service";
    discovery_started=cancelled=false;
    item_stage=1;
    bool modern = false, registered = false;
    Result rc = APT_CheckNew3DS(&modern);
    fouru_debug("Model rc=%08lX New3DS=%d\n", (unsigned long)(u32)rc, modern);
    bool ready = R_SUCCEEDED(rc) && modern;
    
    if (ready) {
        rc = srvIsServiceRegistered(&registered, "i2c::NFC");
        fouru_debug("Registration rc=%08lX present=%d\n", (unsigned long)(u32)rc, registered);
        if (R_SUCCEEDED(rc) && registered) {
            Handle h = 0;
            srvSetBlockingPolicy(true);
            rc = srvGetServiceHandle(&h, "i2c::NFC");
            srvSetBlockingPolicy(false);
            fouru_debug("Open rc=%08lX\n", (unsigned long)(u32)rc);
            if (R_SUCCEEDED(rc)) {
                enable_probe(h);
                if (!complete && (!discovery_started || peer_connect) && can_restart && !cancelled) {
                    fouru_note("Retrying before item transfer.");
                    svcSleepThread(peer_connect ? 300000000LL : 50000000LL);
                    connected=continued=turn=sent_symm=pending_symm=peer_connect=false;
                    offset=ns=nr=acknowledged=link_ack_offset=0;
                    discovery_started=false;
                    enable_probe(h);
                }
                if (complete && can_restart) {
                    item_stage=2;
                    fouru_note("Return phase: keep 4U in app mode.");
                    svcSleepThread(300000000LL);
                    return_phase=true;
                    enable_probe(h);
                }
                if (!dm_written && !success_ack) fouru_note("Return close unconfirmed.");
                if ((dm_written || success_ack) && accepted && can_restart && tama_record(response,received)) {
                    fouru_note("3/4: sending selected item.");
                    link_ack_offset=0;
                    item_stage=3;
                    put_message=item_message; put_size=item_size;
                    offset=ns=nr=acknowledged=0;
                    connected=continued=turn=complete=false;
                    sent_symm=pending_symm=return_phase=false;
                    can_restart=false;
                    svcSleepThread(300000000LL);
                    enable_probe(h);
                    if (complete && can_restart) {
                        item_stage=4;
                        fouru_note("4/4: waiting for toy receipt.");
                        return_phase=true;
                        remote_sap=next_rx=next_tx=total=received=outgoing_len=0;
                        cc_sent=accepted=false;
                        success_submitted=success_ack=false;
                        dm_written=false;
                        svcSleepThread(300000000LL);
                        enable_probe(h);
                    }
                }
                svcCloseHandle(h);
            }
        }
    }
    static char detail[24];
    snprintf(detail,sizeof(detail),"%u/%s",item_stage,stage_label);
    stage_label=detail;
    if (log) { fouru_debug("Final stage %s, acknowledged %u bytes\n",detail,confirmed_bytes); save_trace(log); }
    free(item_message); item_message=NULL;
    if (!modern) return -2;
    if (item_stage==4 && can_restart && accepted && success_submitted && tama_record(response,received)) return 1;
    return item_stage==4 ? -3 : 0;
}
