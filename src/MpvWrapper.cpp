#include "MpvWrapper.h"
#if defined(_WIN32) || defined(_WIN64)
#include <windows.h>
#endif
#include <cstdio>
#include <type_traits>
#include <stdexcept>
#include <string>
#include <thread>
#include <chrono>
#include <cstdarg>
#include <cstring>

MpvWrapper::MpvWrapper()
    : m_mpv(mpv_create(), &::mpv_destroy)
{
  if (!m_mpv)
  {
    std::fprintf(stderr, "[MpvWrapper] mpv_create() returned null\n");
    abort();
  }
  // mpv_create_client() requires the core handle to be initialized first
  // (client.h: "This function can not be called before the main handle was
  // initialized with mpv_initialize()"). mpv_initialize() is called on
  // m_mpvClient in init(), so the core is still uninitialized here; the
  // client handle is therefore created uninitialized and becomes usable
  // once init() calls mpv_initialize(m_mpvClient). Do not move this call
  // after init() without also moving the mpv_initialize() call.
  m_mpvClient = mpv_create_client(m_mpv.get(), "jucevlc");
  if (!m_mpvClient)
  {
    std::fprintf(stderr, "[MpvWrapper] mpv_create_client() returned null\n");
    abort();
  }
  // No file is loaded yet: -1 means "nothing playing". Without this,
  // playing()/isStopped() read uninitialised memory and paint() skips the
  // black background fill, leaving the window transparent over the desktop.
  playlistPos = -1;
  playlistPlayingPos = -1;
  // -1.0 = unset: no time-pos/duration listener event yet. Valid values
  // are >= 0, so GetLength()/GetTime() can tell "unset" from "start of
  // file" and fall back to a synchronous getProperty() only when unset.
  timePos = -1.0;
  duration = -1.0;
  aid = vid = sid = sid2 = -1;
  addEventListener(MPV_EVENT_PROPERTY_CHANGE, [this](void *data)
                   {
      dispatchPropertyChange(static_cast<mpv_event_property *>(data));
    });
}

MpvWrapper::~MpvWrapper()
{
  // Teardown order (verified against contrib/libmpv/lib64/include/mpv/client.h):
  //   1. Stop the event thread.
  //   2. Free the render context.
  //   3. mpv_unobserve_property() on the client handle.
  //   4. mpv_destroy() the client handle (mpv_create_client handle).
  //   5. mpv_terminate_destroy() the core handle (mpv_create handle).
  // Never mpv_destroy() a client handle after its core: mpv_destroy() on
  // the core detaches it and, if it is the last handle, destroys the core
  // (blocking until clients answer MPV_EVENT_SHUTDOWN), leaving the
  // client handle dangling. mpv_terminate_destroy() on the core blocks until
  // all other handles are destroyed, so the client must go first.
  // mpvzobject.cpp frees the render context then calls mpv_terminate_destroy()
  // on the (single) core handle only; mpv_proxy.cpp (MpvHandle::container)
  // sends "quit" and waits a 200 ms grace period before mpv_terminate_destroy()
  // to avoid deadlocking on the dispatch lock. Follow that here.
  if (m_initialized && m_mpvClient != nullptr)
  {
    // "quit" makes the core enter shutdown and deliver MPV_EVENT_SHUTDOWN
    // to the client, which breaks eventLoop()'s mpv_wait_event(-1) block.
    const char *quitArgs[] = {"quit", nullptr};
    mpv_command(m_mpvClient, quitArgs);
    // Grace period for the core to process "quit" (mpv_proxy.cpp: 200 ms).
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  m_eventLoopRunning = false;
  if (m_eventThread.joinable())
    m_eventThread.join();
  if (m_renderContext != nullptr)
  {
    mpv_render_context_free(m_renderContext);
    m_renderContext = nullptr;
  }
  if (m_mpvClient != nullptr)
  {
    mpv_unobserve_property(m_mpvClient, 0);
    mpv_destroy(m_mpvClient);
    m_mpvClient = nullptr;
  }
  if (m_mpv)
  {
    // m_mpv was created with mpv_create() and its deleter is mpv_destroy;
    // replace it with mpv_terminate_destroy() so the core is brought down
    // and waited for, now that the only client handle is already destroyed.
    mpv_handle *core = m_mpv.release(); // unique_ptr::release(): no deleter call
    mpv_terminate_destroy(core);
  }
}

int MpvWrapper::commandv(const char *arg, ...)
{
  std::vector<const char *> args;
  va_list ap;
  va_start(ap, arg);
  for (const char *s = arg; s != nullptr; s = va_arg(ap, const char *))
    args.push_back(s);
  va_end(ap);
  args.push_back(nullptr);
  return mpv_command_async(m_mpvClient, 0, args.data());
}

void MpvWrapper::dispatchEvent(mpv_event *event)
{
  // Lifecycle events are handled internally (mirroring
  // contrib/libmpv/mpvObject.cpp:onMpvEvent) before any user handler, so
  // cached state is reset even if no listener is registered for them.
  switch (event->event_id)
  {
  case MPV_EVENT_START_FILE:
    handleStartFile(static_cast<mpv_event_start_file *>(event->data));
    break;
  case MPV_EVENT_FILE_LOADED:
    handleFileLoaded();
    break;
  case MPV_EVENT_END_FILE:
    handleEndFile(static_cast<mpv_event_end_file *>(event->data));
    break;
  default:
    break;
  }
  auto it = events.find(event->event_id);
  if (it != events.end())
    it->second(event->data);
}

bool MpvWrapper::observeDisplayedProperty(std::string const &name, mpv_format format, bool displayed)
{
  if (m_mpvClient == nullptr)
    return false;
  auto key = std::make_pair(name, format);
  auto it = m_observedProperties.find(key);
  if (it != m_observedProperties.end())
  {
    // Already observed: keep the displayed flag if this call marks it.
    if (displayed)
      it->second = true;
    return false;
  }
  if (mpv_observe_property(m_mpvClient, 0, name.c_str(), format) < 0)
    return false;
  m_observedProperties[key] = displayed;
  return true;
}

bool MpvWrapper::getDisplayedValue(std::string const &name, mpv_format format, int &flag) const
{
  auto it = m_displayedFlag.find(std::make_pair(name, format));
  if (it == m_displayedFlag.end())
    return false;
  flag = it->second;
  return true;
}

bool MpvWrapper::getDisplayedValue(std::string const &name, mpv_format format, int64_t &value) const
{
  auto it = m_displayedInt64.find(std::make_pair(name, format));
  if (it == m_displayedInt64.end())
    return false;
  value = it->second;
  return true;
}

bool MpvWrapper::getDisplayedValue(std::string const &name, mpv_format format, double &value) const
{
  auto it = m_displayedDouble.find(std::make_pair(name, format));
  if (it == m_displayedDouble.end())
    return false;
  value = it->second;
  return true;
}

bool MpvWrapper::getDisplayedValue(std::string const &name, mpv_format format, std::string &value) const
{
  auto it = m_displayedString.find(std::make_pair(name, format));
  if (it == m_displayedString.end())
    return false;
  value = it->second;
  return true;
}

void MpvWrapper::dispatchPropertyChange(mpv_event_property *prop)
{
  if (prop == nullptr || prop->data == nullptr)
    return;
  // MPV_FORMAT_NONE means the property could not be retrieved (client.h:
  // mpv_event_property.format). Ignore/reset rather than dereferencing a
  // stale or absent value.
  if (prop->format == MPV_FORMAT_NONE)
    return;
  // Step 10: update the cached value for displayed properties before
  // dispatching to listeners. The event-thread payload is a pointer to the
  // typed value (client.h: mpv_event_property.data); copy it immediately
  // rather than retaining the pointer.
  auto key = std::make_pair(prop->name, prop->format);
  switch (prop->format)
  {
  case MPV_FORMAT_FLAG:
    m_displayedFlag[key] = *static_cast<int *>(prop->data);
    break;
  case MPV_FORMAT_INT64:
    m_displayedInt64[key] = *static_cast<int64_t *>(prop->data);
    break;
  case MPV_FORMAT_DOUBLE:
    m_displayedDouble[key] = *static_cast<double *>(prop->data);
    break;
  case MPV_FORMAT_STRING:
  {
    char *value = *static_cast<char **>(prop->data);
    if (value != nullptr)
      m_displayedString[key] = value;
    break;
  }
  default:
    break;
  }
  // Only dispatch to a listener registered for exactly this (name, format)
  // pair. The switch below documents the typed payloads libmpv delivers
  // for each format; addPropertyListenerImpl() registers handlers keyed by
  // the same format, so a mismatched format never reaches a handler expecting
  // a different C++ type.
  switch (prop->format)
  {
  case MPV_FORMAT_FLAG:
  case MPV_FORMAT_INT64:
  case MPV_FORMAT_DOUBLE:
  case MPV_FORMAT_STRING:
  case MPV_FORMAT_NODE:
  case MPV_FORMAT_NODE_ARRAY:
  case MPV_FORMAT_NODE_MAP:
  {
    auto it = m_propertyEventsListeners.find(key);
    if (it != m_propertyEventsListeners.end())
      for (auto const &handler : it->second)
        handler(prop->data);
    break;
  }
  case MPV_FORMAT_NONE:
  default:
    return;
  }
  // Step 10: notify the UI (message-thread only via the caller's
  // InvokeLater pattern) so the open menu can forceMenuRefresh(). Only
  // for displayed (MPV menu) properties, not internal listeners such
  // as time-pos, which would refresh the menu on every frame.
  auto observed = m_observedProperties.find(key);
  if (observed != m_observedProperties.end() && observed->second && m_propertyChangeCallback)
    m_propertyChangeCallback(*this);
}

void MpvWrapper::handleStartFile(mpv_event_start_file *startFile)
{
  // mpvObject.cpp:onMpvEvent MPV_EVENT_START_FILE: reset time/size state
  // for the new file. MpvWrapper has no video-size cache (rendering is
  // driven by mpv_render_context_render), so only time/duration reset here.
  (void)startFile;
  // Back to unset (-1.0) so the next GetLength()/GetTime() fall back
  // to a synchronous read until the first listener event for this file.
  timePos = -1.0;
  duration = -1.0;
}

void MpvWrapper::handleFileLoaded()
{
  // mpvObject.cpp:onMpvEvent MPV_EVENT_FILE_LOADED: state becomes
  // VIDEO_PLAYING. MpvWrapper has no explicit state enum; playing() is
  // derived from playlistPlayingPos, which the playlist-playing-pos
  // property observation updates. Step 6: refresh the node caches
  // synchronously so playlist/tracks/audio-devices/bindings are not
  // stale if the property-change events were missed. The GL view is
  // untouched here (overlay hiding is a UI concern, not this handler).
  refreshPlaylist();
  refreshTracks();
  refreshAudioDevices();
  refreshBindings();
}

void MpvWrapper::handleEndFile(mpv_event_end_file *endFile)
{
  // mpvObject.cpp:onMpvEvent MPV_EVENT_END_FILE: record the reason and
  // error for later inspection (e.g. IDLE handling in mpvObject.cpp).
  if (endFile == nullptr)
    return;
  endFileReason = endFile->reason;
  endFileError = endFile->error;
}

void MpvWrapper::waitEvent(double timeout)
{
  while (mpv_event *event = m_mpvClient ? mpv_wait_event(m_mpvClient, timeout) : nullptr)
  {
    if (event->event_id == MPV_EVENT_NONE)
      break;
    dispatchEvent(event);
  }
}

int MpvWrapper::loadConfig(const char *path) { return mpv_load_config_file(m_mpvClient, path); }

void MpvWrapper::render(int w, int h, int fbo)
{
  if (m_renderContext)
  {
    mpv_opengl_fbo framebuffer{fbo, w, h, 0};
    int flip_y = 1;
    mpv_render_param params[]{
        {MPV_RENDER_PARAM_OPENGL_FBO, &framebuffer},
        {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context_render(m_renderContext, params);
  }
}

void MpvWrapper::frameFlipOccured()
{
  if (m_renderContext)
  {
    mpv_render_context_report_swap(m_renderContext);
  }
}

namespace
{

#if defined(_WIN32) || defined(_WIN64)
  // wglGetProcAddress (JUCE OpenGLHelpers::getExtensionFunction) returns
  // NULL for core OpenGL functions (glGenTextures, glCreateProgram, ...)
  // on many Windows drivers. mpv's render-context init then fails with
  // MPV_ERROR_UNSUPPORTED (-18) and aborts inside libmpv. Fall back to
  // GetProcAddress from opengl32.dll, which exports those core functions.
  static void *getProcAddressFromOpenGL32(const char *name)
  {
    static HMODULE hMod = LoadLibraryA("opengl32.dll");
    if (hMod == nullptr)
      return nullptr;
    return reinterpret_cast<void *>(GetProcAddress(hMod, name));
  }
#endif

  static void *getProcAddress(void *ctx, const char *name)
  {
    void *p = ((GLAddrLoadFunc)ctx)(name);
    if (p != nullptr)
      return p;
#if defined(_WIN32) || defined(_WIN64)
    return getProcAddressFromOpenGL32(name);
#else
    return nullptr;
#endif
  }

}

// Event loop: poll the client handle (not the core handle) and dispatch
// every event. The previous loop polled m_mpv and discarded results, so
// property observations and MPV_EVENT_* handlers never fired.
void MpvWrapper::eventLoop()
{
  while (m_eventLoopRunning)
  {
    mpv_event *event = mpv_wait_event(m_mpvClient, -1);
    if (event->event_id == MPV_EVENT_SHUTDOWN)
      break;
    if (event->event_id != MPV_EVENT_NONE)
    {
      std::fprintf(stderr, "[dbg] event id=%d\n", (int)event->event_id);
      dispatchEvent(event);
    }
  }
}

void MpvWrapper::init(GLAddrLoadFunc load, int64_t wid)
{
  // mpv_initialize() must be called exactly once per client: libmpv asserts
  // !mpctx->initialized on a second call (player/main.c:347). JUCE may
  // detach/re-attach the GL context (visibility change), firing
  // newOpenGLContextCreated() again; guard here so a re-init is a no-op.
  if (m_initialized)
  {
    std::fprintf(stderr, "[MpvWrapper] init() skipped: already initialized\n");
    return;
  }
  // No mpv_set_property("wid") before mpv_initialize(): neither reference
  // (contrib/libmpv/mpvObject.cpp, mpvzobject.cpp) sets it. Setting it
  // breaks the render context. Set vo=libmpv before mpv_initialize()
  // (as in mpvObject.cpp:129), so the libmpv render API is used.
  // Pre-init options (samples: mpvzobject.cpp / mpvObject.cpp), all set
  // before mpv_initialize(). Each is guarded by a return-code check and
  // a failure is logged only -- never abort() on an option failure.
  auto setPreInitOption = [&](const char *name, const char *value)
  {
    int rc = setOption(name, value);
    if (rc < 0)
      std::fprintf(stderr, "[MpvWrapper] pre-init option %s=%s failed: err=%d\n", name, value, rc);
  };
  int voErr = setOption("vo", "libmpv");
  if (voErr < 0)
    std::fprintf(stderr, "[MpvWrapper] pre-init option vo=libmpv failed: err=%d\n", voErr);
  setPreInitOption("hwdec-codecs", "all");
  setPreInitOption("interpolation", "yes");
  setPreInitOption("video-sync", "display-resample");
  setPreInitOption("quiet", "yes");
  // mpvObject.cpp: softvol=true (flag) and reset-on-next-file list.
  {
    int rc = setOption("softvol", 1);
    if (rc < 0)
      std::fprintf(stderr, "[MpvWrapper] pre-init option softvol failed: err=%d\n", rc);
  }
  setPreInitOption("reset-on-next-file", "speed,video-aspect,af,sub-visibility,audio-delay,pause");
  int initErr = mpv_initialize(m_mpvClient);
  if (voErr < 0 || initErr < 0)
  {
    std::fprintf(stderr, "[MpvWrapper] init failed: vo err=%d, mpv_initialize err=%d\n", voErr, initErr);
    abort();
  }
  m_initialized = true;

  if (wid == 0)
  {
#if MPV_CLIENT_API_VERSION >= MPV_MAKE_VERSION(2, 0)
    // 2 fields (get_proc_address, get_proc_address_ctx); the deprecated
    // extra_exts field was removed in API 2.0 (mpvzobject.cpp).
    mpv_opengl_init_params iniParams{getProcAddress, (void *)load};
#else
    mpv_opengl_init_params iniParams{getProcAddress, (void *)load, nullptr};
#endif
    mpv_render_param params[]{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &iniParams},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    int rcErr = mpv_render_context_create(&m_renderContext, m_mpvClient, params);
    if (rcErr < 0)
    {
      // Do not abort: the app must stay up (audio/playlist still work)
      // even if the OpenGL render context cannot be created.
      std::fprintf(stderr, "[MpvWrapper] mpv_render_context_create() failed: err=%d; continuing without video rendering\n", rcErr);
      m_renderContext = nullptr;
    }
    else
    {

    mpv_render_context_set_update_callback(
        m_renderContext,
        [](void *ctx)
        {
          MpvWrapper &thisInstance = *static_cast<MpvWrapper *>(ctx);
          if (thisInstance.m_updateCallback)
            thisInstance.m_updateCallback(thisInstance);
        },
        this);
    }
  }

  mpv_request_log_messages(m_mpv.get(), "no");

  mpv_set_wakeup_callback(
      m_mpvClient,
      [](void *ctx)
      {
        MpvWrapper &thisInstance = *static_cast<MpvWrapper *>(ctx);
        if (thisInstance.m_wakeupCallback)
          thisInstance.m_wakeupCallback(thisInstance);
      },
      this);
  m_eventLoopRunning = true;
  m_eventThread = std::thread(&MpvWrapper::eventLoop, this);

  forceWindow = getProperty<int>("force-window");
  addPropertyListeners();
}

std::string MpvWrapper::getProperty(const char *name) const
{
  // mpv_get_property_string() returns NULL on error; "" is the sentinel.
  char *data = mpv_get_property_string(m_mpvClient, name);
  std::string ret = data ? data : "";
  mpv_free(data);
  return ret;
}

int MpvWrapper::setProperty(const char *name, const char *data) const
{
  // Return code checked by callers (e.g. init()'s pre-init options).
  return mpv_set_property_string(m_mpvClient, name, data);
}

template <typename T>
T MpvWrapper::getProperty(const char *name) const
{
  // Sentinel on error: zero-initialised T (0 / 0.0 / empty string / -1 for
  // int64_t). mpv_get_property() leaves *data untouched on failure, so
  // the sentinel is only meaningful if the call is checked.
  T data{0};
  if (mpv_get_property(m_mpvClient, name, MpvFormat<T>, &data) < 0)
  {
    if constexpr (std::is_same_v<std::decay_t<T>, int64_t>)
      return -1;
    return T{0};
  }
  return data;
}

template <typename T>
int MpvWrapper::setProperty(const char *name, T data) const
{
  // Return code is the error indicator; callers must check it.
  return mpv_set_property(m_mpvClient, name, MpvFormat<T>, static_cast<void *>(&data));
}

// Explicit instantiations (declared in MpvWrapper.h) so the MPV menu
// editors can use typed writes via mpv_set_property() instead of the
// string overloads.
template int MpvWrapper::setProperty<int>(const char *name, int data) const;
template int MpvWrapper::setProperty<double>(const char *name, double data) const;
template int MpvWrapper::setProperty<int64_t>(const char *name, int64_t data) const;

int MpvWrapper::setOption(const char *name, const char *data)
{
   return mpv_set_option_string(m_mpvClient, name, data);
}

template <typename T>
int MpvWrapper::setOption(const char *name, T data)
{
  return mpv_set_option(m_mpvClient, name, MpvFormat<T>, static_cast<void *>(&data));
}

// Explicit instantiations (declared in MpvWrapper.h) for typed option
// writes via mpv_set_option().
template int MpvWrapper::setOption<int>(const char *name, int data);
template int MpvWrapper::setOption<double>(const char *name, double data);
template int MpvWrapper::setOption<int64_t>(const char *name, int64_t data);

int MpvWrapper::getPropertyNode(const char *name, mpv_node *node) const
{
  if (node == nullptr)
    return -1;
  // Zero-initialise so a failed call leaves a safe MPV_FORMAT_NONE node
  // (mpv_free_node_contents() is a no-op for MPV_FORMAT_NONE).
  *node = mpv_node{};
  int rc = mpv_get_property(m_mpvClient, name, MPV_FORMAT_NODE, node);
  if (rc < 0)
    *node = mpv_node{};
  return rc;
}

int MpvWrapper::setPropertyNode(const char *name, mpv_node const *node) const
{
  if (node == nullptr)
    return -1;
  return mpv_set_property(m_mpvClient, name, MPV_FORMAT_NODE, const_cast<mpv_node *>(node));
}

int MpvWrapper::commandNode(mpv_node *args, mpv_node *result) const
{
  if (args == nullptr)
    return -1;
  if (result != nullptr)
    *result = mpv_node{};
  int rc = mpv_command_node(m_mpvClient, args, result);
  if (rc < 0 && result != nullptr)
    *result = mpv_node{};
  return rc;
}

int MpvWrapper::commandNodeAsync(uint64_t reply_userdata, mpv_node *args) const
{
  if (args == nullptr)
    return -1;
  return mpv_command_node_async(m_mpvClient, reply_userdata, args);
}

void MpvWrapper::addEventListener(mpv_event_id event, const EventHandler &handler)
{
  events.emplace(event, handler);
}

namespace
{

  void entryField(std::string &f, mpv_node const &value)
  {
    if (value.format == MPV_FORMAT_STRING && value.u.string != nullptr)
      f = value.u.string;
  }
  void entryField(int64_t &f, mpv_node const &value)
  {
    if (value.format == MPV_FORMAT_INT64)
      f = value.u.int64;
  }
  void entryField(bool &f, mpv_node const &value)
  {
    if (value.format == MPV_FORMAT_FLAG)
      f = value.u.flag;
  }
  void entryField(std::filesystem::path &f, mpv_node const &value)
  {
    if (value.format == MPV_FORMAT_STRING && value.u.string != nullptr)
      f = reinterpret_cast<char8_t *>(value.u.string);
  }

  template <typename T>
  bool entryField(const char *k, T &f, char *key, mpv_node const &value)
  {
    if (key != nullptr && strcmp(k, key) == 0)
    {
      entryField(f, value);
      return true;
    }
    return false;
  }

  template <typename T>
  void entry(T &t, int i);
  template <typename T>
  void entry(T &t, char *key, mpv_node const &value);

  template <>
  void entry(MpvWrapper::PlayItem &t, int i) { t.index = i; }
  template <>
  void entry(MpvWrapper::TrackItem &, int) {}
  template <>
  void entry(MpvWrapper::AudioDevice &, int) {}
  template <>
  void entry(MpvWrapper::BindingItem &, int) {}

  template <>
  void entry(MpvWrapper::PlayItem &t, char *key, mpv_node const &value)
  {
    entryField("title", t.title, key, value) ||
        entryField("filename", t.path, key, value);
  }
  template <>
  void entry(MpvWrapper::TrackItem &t, char *key, mpv_node const &value)
  {
    entryField("id", t.id, key, value) ||
        entryField("type", t.type, key, value) ||
        entryField("title", t.title, key, value) ||
        entryField("lang", t.lang, key, value) ||
        entryField("selected", t.selected, key, value);
  }
  template <>
  void entry(MpvWrapper::AudioDevice &t, char *key, mpv_node const &value)
  {
    entryField("name", t.name, key, value) ||
        entryField("description", t.description, key, value);
  }
  template <>
  void entry(MpvWrapper::BindingItem &t, char *key, mpv_node const &value)
  {
    entryField("key", t.key, key, value) ||
        entryField("cmd", t.cmd, key, value) ||
        entryField("comment", t.comment, key, value);
  }
  template <typename T>
  void initlist(std::vector<T> &list, mpv_node const &node)
  {
    // Step 6: top level is MPV_FORMAT_NODE_ARRAY; each entry is a
    // MPV_FORMAT_NODE_MAP (keys/values). A non-array (e.g.
    // MPV_FORMAT_NONE on error) or a non-map entry leaves the cache
    // cleared/skipped rather than dereferencing a null list.
    list.clear();
    if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list != nullptr)
    {
      list.reserve(node.u.list->num);
      for (int i = 0; i < node.u.list->num; ++i)
      {
        auto const &item = node.u.list->values[i];
        T t;
        entry(t, i);
        if (item.format == MPV_FORMAT_NODE_MAP && item.u.list != nullptr)
        {
          for (int j = 0; j < item.u.list->num; j++)
          {
            entry(t, item.u.list->keys[j], item.u.list->values[j]);
          }
        }
        list.emplace_back(std::move(t));
      }
    }
  }
  // refreshPlaylist/refreshTracks/refreshAudioDevices/refreshBindings
  // (defined below, after this namespace) use initlist() above.
}
bool MpvWrapper::refreshPlaylist()
{
  mpv_node node{};
  if (getPropertyNode("playlist", &node) < 0)
    return false;
  initlist(playlist, node);
  mpv_free_node_contents(&node);
  return true;
}

bool MpvWrapper::refreshTracks()
{
  mpv_node node{};
  if (getPropertyNode("track-list", &node) < 0)
    return false;
  initlist(tracks, node);
  mpv_free_node_contents(&node);
  return true;
}

bool MpvWrapper::refreshAudioDevices()
{
  mpv_node node{};
  if (getPropertyNode("audio-device-list", &node) < 0)
    return false;
  initlist(audioDevices, node);
  mpv_free_node_contents(&node);
  return true;
}

bool MpvWrapper::refreshBindings()
{
  mpv_node node{};
  if (getPropertyNode("input-bindings", &node) < 0)
    return false;
  initlist(bindings, node);
  mpv_free_node_contents(&node);
  return true;
}

void MpvWrapper::addPropertyListeners()
{
  // Node lists: MPV_FORMAT_NODE (mpv_node) via MpvFormat<mpv_node>.
  // initlist() handles NODE_ARRAY of NODE_MAP entries.
  addPropertyListener("playlist", [this](mpv_node const &node)
                      { initlist(playlist, node); });
  addPropertyListener("track-list", [this](mpv_node const &node)
                      { initlist(tracks, node); });
  addPropertyListener("audio-device-list", [this](mpv_node const &node)
                      { initlist(audioDevices, node); });
  addPropertyListener("input-bindings", [this](mpv_node const &node)
                      { initlist(bindings, node); });
  // IDs: MPV_FORMAT_INT64 (int64_t listeners; mpvitem.cpp observes
  // aid/sid/secondary-sid as INT64, mpv_proxy.cpp observes aid/sid as
  // INT64). Setters/getters use the same int64_t format.
  addPropertyListener("aid", [this](int64_t val)
                      { aid = val; });
  addPropertyListener("vid", [this](int64_t val)
                      { vid = val; });
  addPropertyListener("sid", [this](int64_t val)
                      { sid = val; });
  addPropertyListener("secondary-sid", [this](int64_t val)
                      { sid2 = val; });
  addPropertyListener("audio-device", [this](char *data)
                      { audioDevice = data; });
  addPropertyListener("cursor-autohide", [this](char *data)
                      { cursorAutohide = data; });
  // Flags: MPV_FORMAT_FLAG via int listeners (MpvFormat<int>).
  // Setters use setProperty(name, int) -> MPV_FORMAT_FLAG.
  addPropertyListener("pause", [this](int flag)
                      { paused = flag; });
  addPropertyListener("mute", [this](int flag)
                      { mute = flag; });
  addPropertyListener("fullscreen", [this](int flag)
                      { fullscreen = flag; });
  addPropertyListener("sub-visibility", [this](int flag)
                      { sidv = flag; });
  addPropertyListener("secondary-sub-visibility", [this](int flag)
                      { sidv2 = flag; });
  addPropertyListener("window-dragging", [this](int flag)
                      { windowDragging = flag; });
  addPropertyListener("keepaspect", [this](int flag)
                      { keepaspect = flag; });
  addPropertyListener("keepaspect-window", [this](int flag)
                      { keepaspectWindow = flag; });
  addPropertyListener("auto-window-resize", [this](int flag)
                      { autoResize = flag; });
  // IDs/volume: MPV_FORMAT_INT64 (int64_t listeners).
  addPropertyListener("volume", [this](int64_t val)
                      { volume = val; });
  addPropertyListener("chapter", [this](int64_t val)
                      { chapter = val; });
  addPropertyListener("playlist-pos", [this](int64_t val)
                      { playlistPos = val; });
  addPropertyListener("playlist-playing-pos", [this](int64_t val)
                      { playlistPlayingPos = val; });
  addPropertyListener("time-pos", [this](double val)
                      { timePos = val; });
  addPropertyListener("duration", [this](double val)
                      { duration = val; });
  // Video-adjust: MPV_FORMAT_DOUBLE (step 6). Samples use INT64, but
  // the player sliders are fractional (0-2 / 0-256); writing double
  // preserves them (mpv converts int64->double per client.h).
  addPropertyListener("brightness", [this](double val)
                      { brightness = val; });
  addPropertyListener("contrast", [this](double val)
                      { contrast = val; });
  addPropertyListener("saturation", [this](double val)
                      { saturation = val; });
  addPropertyListener("gamma", [this](double val)
                      { gamma = val; });
  addPropertyListener("hue", [this](double val)
                      { hue = val; });
  // Delays/sub-scale: MPV_FORMAT_DOUBLE (seconds / factor).
  addPropertyListener("audio-delay", [this](double val)
                      { audioDelay = val; });
  addPropertyListener("sub-delay", [this](double val)
                      { subDelay = val; });
  addPropertyListener("sub-scale", [this](double val)
                      { subScale = val; });
}

// Playback
// play()/pause() write the "pause" flag explicitly (MPV_FORMAT_FLAG via
// MpvFormat<int>) instead of command("play")/command("pause"). Guarded by
// playing() (cached playlistPlayingPos != -1) so pause/resume are no-ops
// when stopped. stop() stays a command("stop").
void MpvWrapper::play() { if (playing()) setProperty("pause", int(0)); }
void MpvWrapper::pause() { if (playing()) setProperty("pause", int(1)); }
void MpvWrapper::stop() { command("stop"); }
bool MpvWrapper::isPlaying() { return playing() && !paused; }
bool MpvWrapper::isPaused() { return playing() && paused; }
bool MpvWrapper::isStopped() { return !playing(); }
int64_t MpvWrapper::GetLength()
{
  // Prefer the cached duration (seconds, updated by the "duration"
  // listener); only fall back to a synchronous getProperty() when the
  // cache is unset (-1.0). mpv duration is seconds, not ms.
  double seconds = duration >= 0.0 ? duration : getProperty<double>("duration");
  int64_t len = static_cast<int64_t>(seconds * 1000.0);
  // Safe sentinel for len == 0 (no file loaded / duration not yet
  // known): 1 ms, so callers dividing by GetLength() (e.g.
  // VideoComponent::updateTimeAndSlider) never divide by zero.
  return len == 0 ? 1 : len;
}
int64_t MpvWrapper::GetTime()
{
  // Prefer the cached timePos (seconds, updated by the "time-pos"
  // listener); only fall back to a synchronous getProperty() when the
  // cache is unset (-1.0). mpv time-pos is seconds, not ms.
  double seconds = timePos >= 0.0 ? timePos : getProperty<double>("time-pos");
  return static_cast<int64_t>(seconds * 1000.0);
}
void MpvWrapper::SetTime(int64_t newTime) { setProperty("time-pos", static_cast<double>(newTime) / 1000.0); }
double MpvWrapper::getDuration() { return duration >= 0.0 ? duration : getProperty<double>("duration"); }
void MpvWrapper::setVolume(double volume)
{
  // Step 6: mpv volume is int64 0..volume-max (mpvzobject.h
  // WRITABLE_PROP_INT("volume"); mpvitem.cpp observes volume/volume-max
  // as MPV_FORMAT_INT64). Round, then clamp to [0, volume-max]
  // (default 200 when volume-max is unavailable). No 0-1 scaling.
  int64_t max = getProperty<int64_t>("volume-max");
  if (max < 0) max = 200;
  int64_t v = static_cast<int64_t>(volume + 0.5);
  if (v < 0) v = 0;
  if (v > max) v = max;
  setProperty("volume", v);
}
double MpvWrapper::getVolume() { return static_cast<double>(getProperty<int64_t>("volume")); }
void MpvWrapper::Mute(bool mute) { setProperty("mute", int(mute ? 1 : 0)); }
bool MpvWrapper::GetMute() { return getProperty<int>("mute") != 0; }
void MpvWrapper::setRate(double percent)
{
  // Player boundary is percent (e.g. 100 = normal); mpv "speed" is a
  // factor. Clamp the factor only (not percent) to a sane default range
  // pending the step-7 probe; do not clamp percent to [25, 400] unless
  // the probe shows mpv rejects values outside it.
  double factor = percent / 100.0;
  if (factor < 0.1) factor = 0.1;
  if (factor > 4.0) factor = 4.0;
  setProperty("speed", factor); // double -> MPV_FORMAT_DOUBLE via MpvFormat<double>
}
double MpvWrapper::getRate() { return getProperty<double>("speed") * 100.0; }
// playlist-pos: MPV_FORMAT_INT64 (int64_t).
void MpvWrapper::setPosition(int64_t pos) { setProperty("playlist-pos", pos); }
int64_t MpvWrapper::getPosition() { return getProperty<int64_t>("playlist-pos"); }

// Playlist
std::vector<std::string> MpvWrapper::getCurrentPlayList()
{
  std::vector<std::string> ret;
  for (auto &item : playlist) ret.emplace_back(item.path.string());
  return ret;
}
int MpvWrapper::addPlayListItem(std::string const& path)
{
  // "loadfile" appends and plays the file; return its playlist index so
  // playPlayListItem() can select it explicitly.
  int index = static_cast<int>(playlist.size());
  commandv("loadfile", path.c_str(), nullptr);
  return index;
}
void MpvWrapper::playPlayListItem(int index)
{
  // commandv() takes const char* args only; passing the int index directly
  // would read garbage as a string. Convert it first.
  std::string idx = std::to_string(index);
  commandv("playlist", "play", idx.c_str(), nullptr);
}
std::string MpvWrapper::getCurrentPlayListItem()
{
  if (playlistPos >= 0 && playlistPos < static_cast<int>(playlist.size())) return playlist[playlistPos].title;
  return "";
}
std::string MpvWrapper::getCurrentPlayListItemMrl()
{
  if (playlistPos >= 0 && playlistPos < static_cast<int>(playlist.size())) return playlist[playlistPos].path.string();
  return "";
}
int MpvWrapper::getCurrentPlayListItemIndex() { return static_cast<int>(playlistPos); }
void MpvWrapper::removePlaylistItem(int index) { commandv("playlist", "remove", nullptr); }
void MpvWrapper::clearPlayList() { command("playlist-clear"); }

// Tracks / subtitles (step 6): IDs are MPV_FORMAT_INT64 (mpvitem.cpp
// observes aid/sid/secondary-sid as INT64; mpv_proxy.cpp sets "aid"/"sid"
// directly). Write and read the same int64_t format, using the real
// property names aid/vid/sid (not audio-in/video-in/sub-idx).
void MpvWrapper::setAudioTrack(int n) { setProperty("aid", static_cast<int64_t>(n)); }
int MpvWrapper::getAudioTrack() { return static_cast<int>(getProperty<int64_t>("aid")); }
std::vector<std::pair<int, std::string>> MpvWrapper::getAudioTrackList()
{
  std::vector<std::pair<int, std::string>> ret;
  for (auto &t : tracks)
    if (t.type == "audio")
      ret.emplace_back(std::make_pair(static_cast<int>(t.id), t.title.empty() ? t.type : t.title));
  return ret;
}
void MpvWrapper::setVideoTrack(int n) { setProperty("vid", static_cast<int64_t>(n)); }
int MpvWrapper::getVideoTrack() { return static_cast<int>(getProperty<int64_t>("vid")); }
std::vector<std::pair<int, std::string>> MpvWrapper::getVideoTrackList()
{
  std::vector<std::pair<int, std::string>> ret;
  for (auto &t : tracks)
    if (t.type == "video")
      ret.emplace_back(std::make_pair(static_cast<int>(t.id), t.title.empty() ? t.type : t.title));
  return ret;
}
std::vector<std::pair<int, std::string>> MpvWrapper::getSubtitles()
{
  std::vector<std::pair<int, std::string>> ret;
  for (auto &t : tracks)
    if (t.type == "sub")
      ret.emplace_back(std::make_pair(static_cast<int>(t.id), t.title));
  return ret;
}
int MpvWrapper::getCurrentSubtitleIndex() { return static_cast<int>(getProperty<int64_t>("sid")); }
void MpvWrapper::setSubtitleIndex(int i) { setProperty("sid", static_cast<int64_t>(i)); }
void MpvWrapper::loadSubtitle(const char* pSubPathName) { commandv("loadfile", pSubPathName, nullptr); }

// Audio channel
MpvWrapper::AudioChannel MpvWrapper::getAudioChannel()
{
  int v = getProperty<int>("audio-channels-int");
  if (v == 0) return MpvWrapperAudioChannel_Error;
  if (v == 1) return MpvWrapperAudioChannel_Stereo;
  if (v == 2) return MpvWrapperAudioChannel_RStereo;
  if (v == 3) return MpvWrapperAudioChannel_Left;
  if (v == 4) return MpvWrapperAudioChannel_Right;
  return MpvWrapperAudioChannel_Dolbys;
}
void MpvWrapper::setAudioChannel(AudioChannel i)
{
  int v = (i == MpvWrapperAudioChannel_Stereo ? 1 : i == MpvWrapperAudioChannel_RStereo ? 2 : i == MpvWrapperAudioChannel_Left ? 3 : i == MpvWrapperAudioChannel_Right ? 4 : 0);
  setProperty("audio-channels-int", v);
}

// Aspect / crop / scale / video adjust
// Aspect: string (MPV_FORMAT_STRING via the string overloads).
// auto-crop / video-adjust: flags via setProperty(name, int).
void MpvWrapper::setAspect(const char* ratio) { setProperty("aspect", ratio); }
std::string MpvWrapper::getAspect() const { return getProperty("aspect"); }
void MpvWrapper::setAutoCrop(bool autoCrop) { setProperty("auto-crop", int(autoCrop ? 1 : 0)); }
bool MpvWrapper::isAutoCrop() { return getProperty<int>("auto-crop") != 0; }
void MpvWrapper::setCrop(std::string const& ratio) { setProperty("crop", ratio.c_str()); }
std::string MpvWrapper::getCrop() { return getProperty("crop"); }
std::vector<std::string> MpvWrapper::getCropList() { return std::vector<std::string>{}; }
// Scale: the player passes percent (25-400, see PlayerMenus
// onMenuVideoOptions) and the VLC wrapper divided by 100. mpv's
// "video-zoom" is a double factor (mpv_proxy.cpp sets it as double);
// "scale" is not a real mpv property, so use video-zoom with the
// same percent<->factor conversion. Aspect stays a string ("aspect").
void MpvWrapper::setScale(double ratio) { setProperty("video-zoom", ratio / 100.0); }
double MpvWrapper::getScale() const { return getProperty<double>("video-zoom") * 100.0; }
void MpvWrapper::setVideoAdjust(bool n) { setProperty("video-adjust", int(n ? 1 : 0)); }
bool MpvWrapper::getVideoAdjust() { return getProperty<int>("video-adjust") != 0; }
// Video-adjust: MPV_FORMAT_DOUBLE writes (step 6), getters return the
// same double unit the setter wrote. No int64 truncation.
void MpvWrapper::setVideoContrast(double n) { setProperty("contrast", n); }
void MpvWrapper::setVideoBrightness(double n) { setProperty("brightness", n); }
void MpvWrapper::setVideoHue(double n) { setProperty("hue", n); }
void MpvWrapper::setVideoSaturation(double n) { setProperty("saturation", n); }
void MpvWrapper::setVideoGamma(double n) { setProperty("gamma", n); }
double MpvWrapper::getVideoContrast() { return getProperty<double>("contrast"); }
double MpvWrapper::getVideoBrightness() { return getProperty<double>("brightness"); }
double MpvWrapper::getVideoSaturation() { return getProperty<double>("saturation"); }
double MpvWrapper::getVideoHue() { return getProperty<double>("hue"); }
double MpvWrapper::getVideoGamma() { return getProperty<double>("gamma"); }

// Delays (step 6): mpv audio-delay/sub-delay are seconds
// (MPV_FORMAT_DOUBLE; mpvitem.cpp observes sub-delay as DOUBLE,
// mpv_proxy.cpp sets sub-delay as double seconds). The player passes
// microseconds (PlayerMenus multiplies by 1e6), so divide by 1e6 on
// write and multiply by 1e6 on read. sub-scale is a factor: no
// scaling (its double listener above is already correct).
void MpvWrapper::setAudioDelay(int64_t delay) { setProperty("audio-delay", static_cast<double>(delay) / 1e6); }
int64_t MpvWrapper::getAudioDelay() { return static_cast<int64_t>(getProperty<double>("audio-delay") * 1e6); }
void MpvWrapper::setSubtitleDelay(int64_t delay) { setProperty("sub-delay", static_cast<double>(delay) / 1e6); }
int64_t MpvWrapper::getSubtitleDelay() { return static_cast<int64_t>(getProperty<double>("sub-delay") * 1e6); }

// Config / vout / aout (step 6): use the correct MPV_FORMAT_* per
// helper and return real getProperty values. Bool helpers use
// MPV_FORMAT_FLAG (int), Int helpers use MPV_FORMAT_INT64, String
// helpers use the string overload. CONFIG_* macros unchanged.
// getConfigOptionInfoInt/String: option-list/property-list return
// names only (no choice metadata in the samples or client.h), so the
// choice lists stay empty rather than inventing values; the current
// value is still returned via getProperty.
bool MpvWrapper::getConfigOptionBool(const char* name) const { return getProperty<int>(name) != 0; }
void MpvWrapper::setConfigOptionBool(const char* name, bool value) { setProperty(name, int(value ? 1 : 0)); }
int MpvWrapper::getConfigOptionInt(const char* name) const { return static_cast<int>(getProperty<int64_t>(name)); }
void MpvWrapper::setConfigOptionInt(const char* name, int value) { setProperty(name, static_cast<int64_t>(value)); }
std::string MpvWrapper::getConfigOptionString(const char* name) const { return getProperty(name); }
void MpvWrapper::setConfigOptionString(const char* name, std::string const& value) { setProperty(name, value.c_str()); }
std::pair<int, std::vector<std::pair<int, std::string>>> MpvWrapper::getConfigOptionInfoInt(const char* name) const { return std::make_pair(static_cast<int>(getProperty<int64_t>(name)), std::vector<std::pair<int, std::string>>{}); }
std::pair<std::string, std::vector<std::pair<std::string, std::string>>> MpvWrapper::getConfigOptionInfoString(const char* name) const { return std::make_pair(getProperty(name), std::vector<std::pair<std::string, std::string>>{}); }
void MpvWrapper::setVoutOptionInt(const char* name, int v) { setOption(name, static_cast<int64_t>(v)); }
int MpvWrapper::getVoutOptionInt(const char* name) { return static_cast<int>(getProperty<int64_t>(name)); }
void MpvWrapper::setAoutFilterOptionString(const char* name, std::string const& filter, std::string const& v) { setOption(name, v.c_str()); }
std::string MpvWrapper::getAoutFilterOptionString(const char* name) { return getProperty(name); }

// Audio output
void MpvWrapper::setAudioOutputDevice(std::string const& output, std::string const& device) { setProperty("audio-device", device.c_str()); } // string property
std::vector<std::pair<std::pair<std::string, std::string>, std::vector<std::pair<std::string, std::string>>> > MpvWrapper::getAudioOutputList() const
{
  std::vector<std::pair<std::pair<std::string, std::string>, std::vector<std::pair<std::string, std::string>>> > ret;
  for (auto &d : audioDevices) ret.emplace_back(std::make_pair(std::make_pair(d.name, d.description), std::vector<std::pair<std::string, std::string>>{}));
  return ret;
}

// Info
std::string MpvWrapper::getInfo() const { return std::string(std::to_string(mpv_client_api_version())); }

std::vector<std::pair<std::string, std::string> > VLCUPNPMediaList::getUPNPList(std::vector<std::string> const& path)
{
  // TODO
  return {};
}