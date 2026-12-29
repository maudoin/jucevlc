#pragma once

#include <string>
#include <vector>
#include <map>
#include <functional>
#include <filesystem>
#include <memory>
#include <atomic>
#include <thread>
#include <mpv/client.h>
#include <mpv/render_gl.h>

// VLC CONFIG_* constants (VLCWrapper.h:24-45) - mpv equivalents via
// getConfigOption*/setConfigOption* (see MpvWrapper.cpp). VLC-specific
// names kept for caller compatibility; no direct mpv property mapping
// for freetype/postproc/deinterlace/equalizer/audio-visual/audio.
#define CONFIG_BOOL_OPTION_HARDWARE "ffmpeg-hw"
#define CONFIG_INT_OPTION_SUBTITLE_SIZE "freetype-rel-fontsize" //int list
#define CONFIG_INT_OPTION_SUBTITLE_OUTLINE_THICKNESS "freetype-outline-thickness" //int list
#define CONFIG_INT_OPTION_VIDEO_QUALITY "postproc-q"
#define CONFIG_INT_OPTION_VIDEO_DEINTERLACE "deinterlace"
#define CONFIG_STRING_OPTION_VIDEO_DEINTERLACE_MODE "deinterlace-mode"
#define CONFIG_COLOR_OPTION_SUBTITLE_COLOR "freetype-color"
#define CONFIG_COLOR_OPTION_SUBTITLE_OUTLINE_COLOR "freetype-outline-color"
#define CONFIG_INT_OPTION_SUBTITLE_MARGIN "sub-margin"
#define CONFIG_INT_OPTION_SUBTITLE_OPACITY "freetype-opacity"
#define CONFIG_INT_OPTION_SUBTITLE_OUTLINE_OPACITY "freetype-outline-opacity"
#define CONFIG_INT_OPTION_SUBTITLE_SHADOW_OPACITY "freetype-shadow-opacity"
#define CONFIG_COLOR_OPTION_SUBTITLE_SHADOW_COLOR "freetype-shadow-color"
#define CONFIG_INT_OPTION_SUBTITLE_BACKGROUND_OPACITY "freetype-background-opacity"
#define CONFIG_COLOR_OPTION_SUBTITLE_BACKGROUND_COLOR "freetype-background-color"
#define CONFIG_STRING_OPTION_AUDIO_EQUALIZER_PRESET "equalizer-preset"
#define CONFIG_BOOL_OPTION_AUDIO_EQUALIZER_2PASS "equalizer-2pass"
#define CONFIG_STRING_OPTION_AUDIO_DEVICE "audio-device"
#define CONFIG_INT_OPTION_AUDIO_CHANNELS "audio-channels"
#define CONFIG_STRING_OPTION_AUDIO_VISUAL "audio-visual"
#define CONFIG_STRING_OPTION_AUDIO_OUT "audio"

class DisplayCallback
{
public:
	virtual ~DisplayCallback(){}
	virtual void *vlcLock(void **p_pixels) = 0;

	virtual void vlcUnlock(void *id, void *const *p_pixels) = 0;

	virtual void vlcDisplay(void *id) = 0;

};
class InputCallBack
{
public:
	virtual ~InputCallBack(){}
	virtual void vlcPopupCallback(bool show) = 0;
	virtual void vlcFullScreenControlCallback() = 0;
};
class MouseInputCallBack
{
public:
	virtual ~MouseInputCallBack(){}
	virtual void vlcMouseMove(int x, int y, int button) = 0;
	virtual void vlcMouseClick(int x, int y, int button) = 0;
};
class EventCallBack
{
public:
	virtual ~EventCallBack(){}
	virtual void vlcTimeChanged(int64_t newTime) = 0;
	virtual void vlcPaused() = 0;
	virtual void vlcStarted() = 0;
	virtual void vlcStopped() = 0;
};
class AudioCallback
{
public:
	virtual void vlcAudioPlay(const void *samples, unsigned count, int64_t pts)=0;
	virtual void vlcAudioPause(int64_t pts)=0;
	virtual void vlcAudioResume(int64_t pts)=0;
	virtual void vlcAudioFush(int64_t pts)=0;
	virtual void vlcAudioDrain()=0;
};

class VLCUPNPMediaList
{
	void init();
public:
	VLCUPNPMediaList(void);
	~VLCUPNPMediaList(void);

	std::vector<std::pair<std::string, std::string> > getUPNPList(std::vector<std::string> const& path);
};

template <typename T>
struct MpvFormatImpl;
template <>
struct MpvFormatImpl<mpv_node> : public std::integral_constant<mpv_format, MPV_FORMAT_NODE>
{
};
template <>
struct MpvFormatImpl<char *> : public std::integral_constant<mpv_format, MPV_FORMAT_STRING>
{
};
template <>
struct MpvFormatImpl<int> : public std::integral_constant<mpv_format, MPV_FORMAT_FLAG>
{
};
template <>
struct MpvFormatImpl<int64_t> : public std::integral_constant<mpv_format, MPV_FORMAT_INT64>
{
};
template <>
struct MpvFormatImpl<double> : public std::integral_constant<mpv_format, MPV_FORMAT_DOUBLE>
{
};
template <typename T>
constexpr mpv_format MpvFormat = MpvFormatImpl<std::decay_t<T>>::value;

typedef void *(*GLAddrLoadFunc)(const char *name);
class MpvWrapper
{
public:

  using EventHandler = std::function<void(void *)>;
  using Callback = std::function<void(MpvWrapper &)>;
  struct TrackItem
  {
    int64_t id;
    std::string type, title, lang;
    bool selected;
  };

  struct PlayItem
  {
    int64_t index;
    std::string title;
    std::filesystem::path path;
  };

  struct BindingItem
  {
    std::string key, cmd, comment;
  };

  struct AudioDevice
  {
    std::string name, description;
  };

  MpvWrapper();
  ~MpvWrapper();

  // VLC callback equivalents (VLCWrapper.h:58-90,133-139): no direct mpv
  // equivalents. Use addEventListener/addPropertyListener + init/render/
  // frameFlipOccured instead. SetOutputWindow -> init(wid),
  // SetDisplayCallback -> render/frameFlipOccured,
  // SetBufferFormat -> render(w,h,fbo), SetEventCallBack -> addEventListener,
  // SetInputCallBack/setMouseInputCallBack/hasMouseInputCallBack -> none.
  // render() is called unconditionally every frame while playing from
  // VideoComponent::renderOpenGL() (no mustRender() gating: the update
  // callback may not fire reliably).
  void SetEventCallBack(void *cb) { /* replaced by addEventListener */ }
  void SetInputCallBack(void *cb) { /* no mpv equivalent */ }
  void SetDisplayCallback(void *cb) { /* replaced by render */ }
  void SetOutputWindow(void *pHwnd) { /* replaced by init(wid) */ }
  void SetBufferFormat(int imageWidth, int imageHeight, int imageStride) { /* replaced by render(w,h,fbo) */ }
  bool setMouseInputCallBack(void *cb) { return false; }
  bool hasMouseInputCallBack() const { return false; }
  void init(GLAddrLoadFunc load, int64_t wid = 0);
  void render(int w, int h, int fbo = 0);
  void frameFlipOccured();
  void waitEvent(double timeout = 0);
  int loadConfig(const char *path);

  bool playing() { return playlistPlayingPos != -1; }
  bool allowDrag() { return windowDragging && !fullscreen; }

  void setWakeupCallback(Callback const &cb) { m_wakeupCallback = cb; }
  void setUpdateCallback(Callback const &cb) { m_updateCallback = cb; }
  // Step 10 (two-way binding): invoked from the event thread on
  // MPV_EVENT_PROPERTY_CHANGE for a displayed property only. Callers must
  // defer any UI work to the message thread (existing InvokeLater pattern);
  // this callback itself must not touch JUCE UI directly.
  void setPropertyChangeCallback(Callback const &cb) { m_propertyChangeCallback = cb; }

  // Observe a displayed property once per (name, format) pair. The
  // deduplicated set m_observedProperties guards against duplicate
  // mpv_observe_property() calls when a menu is rebuilt. Returns true if
  // this call registered a new observation, false if already observed.
  // displayed=true marks the property as shown in the MPV menu, so
  // dispatchPropertyChange() notifies the UI (forceMenuRefresh) only
  // for those, not for internal listeners such as time-pos.
  bool observeDisplayedProperty(std::string const &name, mpv_format format, bool displayed = false);

  // Cached value of a displayed property, updated by dispatchPropertyChange()
  // on MPV_EVENT_PROPERTY_CHANGE. Returns false if not observed/cached.
  bool getDisplayedValue(std::string const &name, mpv_format format, int &flag) const;
  bool getDisplayedValue(std::string const &name, mpv_format format, int64_t &value) const;
  bool getDisplayedValue(std::string const &name, mpv_format format, double &value) const;
  bool getDisplayedValue(std::string const &name, mpv_format format, std::string &value) const;

  inline int command(std::string args) { return mpv_command_string(m_mpvClient, args.c_str()); }
  inline int command(const char *args) { return mpv_command_string(m_mpvClient, args); }
  inline int command(const char *args[]) { return mpv_command_async(m_mpvClient, 0, args); }
  int commandv(const char *arg, ...);

  std::string getProperty(const char *name) const;
  int setProperty(const char *name, const char *data) const;
  template <typename T>
  T getProperty(const char *name) const;
  template <typename T>
  int setProperty(const char *name, T data) const;

  // Typed node API (step 6). getPropertyNode() calls mpv_get_property()
  // with MPV_FORMAT_NODE; on success (rc >= 0) the caller owns *node and
  // must call mpv_free_node_contents(node) (only on success). On error
  // *node is zero-initialised (format MPV_FORMAT_NONE) and rc < 0 is
  // returned. setPropertyNode() calls mpv_set_property() with
  // MPV_FORMAT_NODE; the caller keeps ownership of *node.
  // commandNode() calls mpv_command_node(); on success (rc >= 0) and
  // result != nullptr the caller owns *result and must call
  // mpv_free_node_contents(result). commandNodeAsync() calls
  // mpv_command_node_async() and reports via MPV_EVENT_COMMAND_REPLY.
  int getPropertyNode(const char *name, mpv_node *node) const;
  int setPropertyNode(const char *name, mpv_node const *node) const;
  int commandNode(mpv_node *args, mpv_node *result) const;
  int commandNodeAsync(uint64_t reply_userdata, mpv_node *args) const;

  // Synchronous refresh of the cached node lists, reusing the
  // initlist/entryField node-walking helpers (previously only fed by
  // MPV_EVENT_PROPERTY_CHANGE). Each returns false if the property
  // could not be retrieved as a node.
  bool refreshPlaylist();
  bool refreshTracks();
  bool refreshAudioDevices();
  bool refreshBindings();

  int setOption(const char *name, const char *data);
  template <typename T>
  int setOption(const char *name, T data);

  void addEventListener(mpv_event_id event, const EventHandler &handler);

  template <typename F>
  void addPropertyListener(const std::string &name, F &&handler)
  {
    addPropertyListenerImpl(name, std::function(handler));
  }

  // Typed setters are instantiated explicitly in MpvWrapper.cpp (step 9
  // noted they were only visible there); PlayerMenus calls
  // setProperty<int>/setProperty<double>/setOption<int>/setOption<double>
  // via the template declarations above.

  // Playback
  void play();
  void pause();
  void stop();
  bool isPlaying();
  // VLC aliases (VLCWrapper.h:145-161): Pause/Play/Stop/isPaused/isStopped/GetLength
  void Pause() { pause(); }
  void Play() { play(); }
  void Stop() { stop(); }
  bool isPaused();
  bool isStopped();
  int64_t GetLength(); // mpv "duration" in seconds, scaled to ms (see MpvWrapper.cpp)
  int64_t GetTime();
  void SetTime(int64_t newTime);
  double getDuration();
  void setVolume(double volume);
  double getVolume();
  void Mute(bool mute = true);
  bool GetMute();
  void setRate(double rate);
  double getRate();
  void setPosition(int64_t pos);
  int64_t getPosition();

  // Playlist
  std::vector<std::string> getCurrentPlayList();
  int addPlayListItem(std::string const& path);
  void playPlayListItem(int index);
  std::string getCurrentPlayListItem();
  std::string getCurrentPlayListItemMrl();
  int getCurrentPlayListItemIndex();
  void removePlaylistItem(int index);
  void clearPlayList();

  // Tracks / subtitles
  void setAudioTrack(int n);
  int getAudioTrack();
  std::vector<std::pair<int, std::string>> getAudioTrackList();
  void setVideoTrack(int n);
  int getVideoTrack();
  std::vector<std::pair<int, std::string>> getVideoTrackList();
  std::vector<std::pair<int, std::string>> getSubtitles();
  int getCurrentSubtitleIndex();
  void setSubtitleIndex(int i);
  void loadSubtitle(const char* pSubPathName);

  // Audio channel
  enum AudioChannel { MpvWrapperAudioChannel_Error, MpvWrapperAudioChannel_Stereo, MpvWrapperAudioChannel_RStereo, MpvWrapperAudioChannel_Left, MpvWrapperAudioChannel_Right, MpvWrapperAudioChannel_Dolbys };
  AudioChannel getAudioChannel();
  void setAudioChannel(AudioChannel i);

  // Aspect / crop / scale / video adjust
  void setAspect(const char* ratio);
  std::string getAspect() const;
  void setAutoCrop(bool autoCrop);
  bool isAutoCrop();
  void setCrop(std::string const& ratio);
  std::string getCrop();
  std::vector<std::string> getCropList();
  void setScale(double ratio);
  double getScale() const;
  void setVideoAdjust(bool n);
  bool getVideoAdjust();
  void setVideoContrast(double n);
  void setVideoBrightness(double n);
  void setVideoHue(double n);
  void setVideoSaturation(double n);
  void setVideoGamma(double n);
  double getVideoContrast();
  double getVideoBrightness();
  double getVideoSaturation();
  double getVideoHue();
  double getVideoGamma();

  // Delays
  void setAudioDelay(int64_t delay);
  int64_t getAudioDelay();
  void setSubtitleDelay(int64_t delay);
  int64_t getSubtitleDelay();

  // Config / vout / aout
  bool getConfigOptionBool(const char* name) const;
  void setConfigOptionBool(const char* name, bool value);
  int getConfigOptionInt(const char* name) const;
  void setConfigOptionInt(const char* name, int value);
  std::string getConfigOptionString(const char* name) const;
  void setConfigOptionString(const char* name, std::string const& value);
  std::pair<int, std::vector<std::pair<int, std::string>>> getConfigOptionInfoInt(const char* name) const;
  std::pair<std::string, std::vector<std::pair<std::string, std::string>>> getConfigOptionInfoString(const char* name) const;
  void setVoutOptionInt(const char* name, int v);
  int getVoutOptionInt(const char* name);
  void setAoutFilterOptionString(const char* name, std::string const& filter, std::string const& v);
  std::string getAoutFilterOptionString(const char* name);

  // Audio output
  void setAudioOutputDevice(std::string const& output, std::string const& device);
  std::vector<std::pair<std::pair<std::string, std::string>, std::vector<std::pair<std::string, std::string>>> > getAudioOutputList() const;

  // Info
  std::string getInfo() const;


private:
  template <typename T>
  void addPropertyListenerImpl(const std::string &name, const std::function<void(T data)> &handler)
  {
    // Append: multiple handlers may register for the same (name, format)
    // pair (e.g. the wrapper cache and the UI). All are dispatched to.
    m_propertyEventsListeners[std::make_pair(name, MpvFormat<T>)].push_back(
        [handler](void *data)
        { handler(*(std::decay_t<T> *)data); });
    // Deduplicated: only the first registration for a (name, format)
    // pair calls mpv_observe_property().
    observeDisplayedProperty(name, MpvFormat<T>);
  }

  void addPropertyListeners();
  void dispatchEvent(mpv_event *event);
  void dispatchPropertyChange(mpv_event_property *prop);
  void handleStartFile(mpv_event_start_file *startFile);
  void handleFileLoaded();
  void handleEndFile(mpv_event_end_file *endFile);
  void eventLoop();

  int64_t wid = 0;
  // unique_ptr (not shared_ptr): the destructor releases the raw handle
  // and calls mpv_terminate_destroy() itself, bypassing the mpv_destroy
  // deleter. shared_ptr has no release() and its deleter cannot be
  // replaced after construction.
  std::unique_ptr<mpv_handle, void (*)(mpv_handle *)> m_mpv;
  mpv_handle *m_mpvClient = nullptr;
  mpv_render_context *m_renderContext = nullptr;
  bool m_initialized = false;
  std::atomic<bool> m_eventLoopRunning{false};
  std::thread m_eventThread;
  Callback m_wakeupCallback, m_updateCallback, m_propertyChangeCallback;
  // Step 10: deduplicated set of (name, format) pairs already passed to
  // mpv_observe_property(), plus the last value seen for each. The bool
  // is true only for properties displayed in the MPV menu.
  std::map<std::pair<std::string, mpv_format>, bool> m_observedProperties;
  std::map<std::pair<std::string, mpv_format>, int> m_displayedFlag;
  std::map<std::pair<std::string, mpv_format>, int64_t> m_displayedInt64;
  std::map<std::pair<std::string, mpv_format>, double> m_displayedDouble;
  std::map<std::pair<std::string, mpv_format>, std::string> m_displayedString;
  // cached m_mpvClient properties
  std::vector<PlayItem> playlist;
  std::vector<TrackItem> tracks;
  std::vector<AudioDevice> audioDevices;
  std::vector<BindingItem> bindings;
  std::string audioDevice, cursorAutohide;
  int64_t aid, vid, sid, sid2;
  int64_t chapter, volume, playlistPos, playlistPlayingPos;
  // Video-adjust values are kept as double (step 6): setters/getters and
  // listeners all use MPV_FORMAT_DOUBLE, preserving fractional slider
  // values instead of truncating to int64.
  double brightness, contrast, saturation, gamma, hue;
  // timePos/duration are seconds (MPV_FORMAT_DOUBLE listeners). -1.0
  // means unset (no listener event yet); GetLength()/GetTime() then
  // fall back to a synchronous getProperty() call.
  double timePos, duration;
  double audioDelay, subDelay, subScale;
  mpv_end_file_reason endFileReason = MPV_END_FILE_REASON_EOF;
  int endFileError = 0;
  bool paused, mute, fullscreen, sidv, sidv2, forceWindow;
  bool keepaspect, keepaspectWindow, windowDragging, autoResize;

  std::map<mpv_event_id, EventHandler> events;
  // Multiple handlers per (name, format) pair; dispatchPropertyChange()
  // invokes all of them. Observation itself stays deduplicated via
  // m_observedProperties / observeDisplayedProperty().
  std::map<std::pair<std::string, mpv_format>, std::vector<EventHandler>> m_propertyEventsListeners;
};
