#include "rtc_client/media/audio.h"
#include "test.h"
#include <limits>
#include <sstream>
#ifdef RTC_TEST_WITH_TLS
#include <asio/ssl.hpp>
#endif
using namespace rtc_client;
using namespace rtc_client::media;
namespace {
struct Section {std::string kind,mid;unsigned port;};
std::vector<Section> sections(const std::string& sdp) {
  std::vector<Section> result;
  std::istringstream lines(sdp);
  std::string line;
  while(std::getline(lines,line)) {
    if(!line.empty() && line.back()=='\r')line.pop_back();
    if(line.rfind("m=",0)==0) {
      Section section;
      std::istringstream values(line.substr(2));values>>section.kind>>section.port;
      CHECK(!values.fail());result.push_back(std::move(section));
    } else if(line.rfind("a=mid:",0)==0 && !result.empty())result.back().mid=line.substr(6);
  }
  return result;
}
// A valid mixed offer derived from the live SDK's real audio offer. Transport
// credentials stay in memory; this fixture never logs SDP or opens a camera.
std::string mixed_offer(const std::string& audio,unsigned videos,bool paused=false) {
  std::string transport,line;
  std::istringstream lines(audio);
  while(std::getline(lines,line)) {
    if(!line.empty() && line.back()=='\r')line.pop_back();
    if(line.rfind("a=ice-",0)==0 || line.rfind("a=fingerprint:",0)==0 || line.rfind("a=setup:",0)==0)
      transport+=line+"\r\n";
  }
  CHECK(!transport.empty());
  auto result=audio;
  const auto group=result.find("a=group:BUNDLE ");CHECK(group!=std::string::npos);
  auto end=result.find("\r\n",group);CHECK(end!=std::string::npos);
  for(unsigned i=0;i<videos;++i) {
    const auto mid="video"+std::to_string(i);
    result.insert(end," "+mid);end+=mid.size()+1;
    result+="m=video 9 UDP/TLS/RTP/SAVPF 120\r\nc=IN IP4 0.0.0.0\r\na=mid:"+mid+"\r\n"+
      transport+"a=rtcp-mux\r\na="+(paused?"inactive":"sendonly")+
      "\r\na=rtpmap:120 H264/90000\r\na=fmtp:120 packetization-mode=1;profile-level-id=42e01f;level-asymmetry-allowed=1\r\n"+
      "a=msid:remote screen"+std::to_string(i)+"\r\na=ssrc:"+std::to_string(90001+i)+" cname:remote\r\n";
  }
  return result;
}
void check_mixed(Audio& audio,const std::string& offer,unsigned videos) {
  const auto answer=audio.answer(offer);
  const auto parsed=sections(answer.at("sdp").get<std::string>());
  CHECK(parsed.size()==videos+1);
  CHECK(parsed[0].kind=="audio");CHECK(parsed[0].port!=0);
  for(unsigned i=0;i<videos;++i) {
    CHECK(parsed[i+1].kind=="video");CHECK(parsed[i+1].port==0);
    CHECK(parsed[i+1].mid=="video"+std::to_string(i));
  }
  CHECK(answer.at("audio_receivers")==1);
  CHECK(answer.at("video_rejected")==videos);
}
}
int main() { return test_main([] {
#ifdef RTC_TEST_WITH_TLS
  asio::ssl::context context(asio::ssl::context::tls_client);
  context.set_verify_mode(asio::ssl::verify_peer);
  CHECK(context.native_handle()!=nullptr);
#endif
  auto gate=std::make_shared<MicrophoneGate>();
  AudioOptions options;options.backend="fake";
  auto audio=make_webrtc_audio(options,Json::array(),gate,[](std::string,Json){});
  CHECK(audio->stats().at("audio_device").at("playout_channels")==1);
  CHECK(!gate->is_open());
  const auto offer=audio->offer();
  CHECK(offer.at("tracks").size()==1);
  CHECK(offer.at("tracks")[0].at("kind")=="audio");
  const auto sdp=offer.at("sdp").get<std::string>();
  CHECK(sdp.find("opus/48000")!=std::string::npos);
  CHECK(sdp.find("m=video ")==std::string::npos);
  CHECK(!gate->is_open());
  const auto ticket=gate->begin_open_request();CHECK(gate->open_if_current(ticket));
  audio->mute(true);CHECK(!gate->is_open());CHECK(!gate->open_if_current(ticket));
  check_mixed(*audio,mixed_offer(sdp,1),1);
  check_mixed(*audio,mixed_offer(sdp,1),1);
  check_mixed(*audio,mixed_offer(sdp,2),2);
  check_mixed(*audio,mixed_offer(sdp,2,true),2);
  check_mixed(*audio,mixed_offer(sdp,2),2);
  CHECK(!gate->is_open());
  CHECK(audio->stats().contains("send"));
  audio->set_gain(0.0);
  CHECK(audio->stats().at("audio_device").at("playout_gain")==0.0);
  audio->set_gain(0.03);
  CHECK(audio->stats().at("audio_device").at("playout_gain")==0.03);
  for(const double value:{-0.1,1.1,std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::quiet_NaN()}) {
    bool invalid=false;
    try{audio->set_gain(value);}catch(const Error& e){invalid=e.code==400;}
    CHECK(invalid);
    CHECK(audio->stats().at("audio_device").at("playout_gain")==0.03);
  }
  audio.reset();CHECK(!gate->is_open());
}); }
