
#include "VideoComponent.h"
#include <cstdio>
#include "HueSelector.h"
#include "Icons.h"
#include "MenuComponent.h"
#include "Languages.h"
#include "FileSorter.h"
#include "InvokeLater.h"
#include "Extensions.h"
#include <algorithm>
#include <set>
#include <format>
#include <functional>
#include <regex>
#include <variant>

#define DISAPEAR_DELAY_MS 500
#define DISAPEAR_SPEED_MS 500
#define FAST_FORWARD_ACTIVATION_TIME_MS 500
#define FAST_FORWARD_RATE 200
#define TIME_JUMP 10000
#define VOLUME_SCROLL_STEP 2.


using namespace std::placeholders;

namespace
{

////////////////////////////////////////////////////////////
//
// NATIVE VLC COMPONENT
//
////////////////////////////////////////////////////////////
class RemovedVLCNativePopup2;

////////////////////////////////////////////////////////////
//
// TITLE COMPONENT
//
////////////////////////////////////////////////////////////
class TitleComponent   : public juce::Component
{
	juce::Component* m_componentToMove;
	juce::ComponentDragger dragger;
	std::string m_title;
	std::string m_defaultTitle;
	bool m_allowDrag;
	juce::String m_currentTimeString;
public:
	TitleComponent(juce::Component* componentToMove, std::string const& defaultTitle)
		:juce::Component("Title")
		,m_componentToMove(componentToMove)
		,m_defaultTitle(defaultTitle)
		,m_allowDrag(false)
		,m_currentTimeString()
	{
		setOpaque(false);
	}
	virtual ~TitleComponent() = default;
	void setTitle(std::string const& title)
	{
		m_title=title;
		if (title.empty())
		{
			m_currentTimeString="";
		}
	}
	void allowDrag(bool allow){m_allowDrag=allow;}
    void setTime(juce::int64 time, juce::int64 len)
	{
		juce::int64 current = juce::Time::currentTimeMillis();
		juce::int64 eta = current + len - time;

		m_currentTimeString = juce::Time(current).formatted("%H:%M") + juce::Time(eta).formatted(" -> %H:%M");
	}
	void paint (juce::Graphics& g)
	{
		juce::String title = juce::String::fromUTF8((m_title.empty()? m_defaultTitle:m_title).c_str());
		juce::Font f = g.getCurrentFont().withHeight((float)getHeight());
		//f.setTypefaceName("Times New Roman");//"Forgotten Futurist Shadow");
		f.setStyleFlags(juce::Font::plain);
		g.setFont(f);
		float textWidth = f.getStringWidthFloat(title);
		float rightBorder = 2.f*getHeight();
		textWidth = getWidth() - rightBorder;

		g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha(0.f),
											getWidth()/2.f, (float)getHeight(),
											juce::Colours::black,
											getWidth()/2.f, 0.f,
											false));
		g.fillRect(0.f, 0.f, float(getWidth()), float(getHeight()));


		g.setColour (juce::Colours::white);
		g.drawFittedText (title,
							2, 2,(int)textWidth-4,getHeight()-4,
							juce::Justification::centredLeft,
							1, //1 line
							1.f//no h scale
							);

		if(!m_title.empty())
		{
			float timeWidth = f.getStringWidthFloat(m_currentTimeString);
			g.drawFittedText (m_currentTimeString,
				getWidth()-timeWidth-4, 2, timeWidth+2, getHeight()-4,
				juce::Justification::centredRight,
				1, //1 line
				1.f//no h scale
				);
		}
	}
	void mouseDown (const juce::MouseEvent& e)
	{
		if(e.eventComponent == this && isVisible() && m_allowDrag)
		{
			dragger.startDraggingComponent (m_componentToMove, e.getEventRelativeTo(m_componentToMove));
		}
	}

	void mouseDrag (const juce::MouseEvent& e)
	{
		if(e.eventComponent == this && isVisible() && m_allowDrag)
		{
			dragger.dragComponent (m_componentToMove, e.getEventRelativeTo(m_componentToMove), nullptr);
		}
	}
};

class FileMenuComponent : public MenuComponent
{
	std::unique_ptr<juce::Drawable> m_appImage;
public:

	FileMenuComponent()
    : m_appImage(juce::Drawable::createFromImageData (Icons::mpv_svg, Icons::mpv_svgSize))
	{}
	virtual ~FileMenuComponent() = default;

	void paint (juce::Graphics& g) final
	{
		float w2 = getWidth()/2.f;
		float h2 = getHeight()/2.f;
		g.fillAll(juce::Colours::black);
		m_appImage->drawWithin(g, {w2, h2, w2, h2}, juce::RectanglePlacement::xRight|juce::RectanglePlacement::yBottom, 1.f);
	}
};

class OptionMenuComponent : public MenuComponent
{
	std::vector<std::unique_ptr<juce::Drawable>> m_appImage;
public:
	using MenuComponent::MenuComponent;
	virtual ~OptionMenuComponent() = default;

	void paint (juce::Graphics& g) final
	{
		float w = (float)getWidth();
		float h = (float)getHeight();
		float const roundness = 0.01f*getParentWidth();
		static const juce::Colour color(uint8(20), uint8(20), uint8(20), 0.9f);
		g.setColour (color);
		g.fillRoundedRectangle(0, 0, w, h, roundness);
	}
};

}
////////////////////////////////////////////////////////////
//
// MAIN COMPONENT
//
////////////////////////////////////////////////////////////
VideoComponent::VideoComponent(const juce::String& commandLine)
	:juce::Component("JuceVLC")
	, m_canHideOSD(true)
	, m_backgroundTasks("BG tasks")
	, m_fileMenu(std::make_unique<FileMenuComponent>())
	, m_optionsMenu(std::make_unique<OptionMenuComponent>([this]{this->updateOptionMenuBounds();}))
	, controlComponent(std::make_unique<ControlComponent>())
    , settingsImage    (juce::Drawable::createFromImageData (Icons::settings_svg, Icons::settings_svgSize))
    , openSettingsImage(juce::Drawable::createFromImageData (Icons::settings_open_svg, Icons::settings_open_svgSize))
    , audioImage       (juce::Drawable::createFromImageData (Icons::audio_svg, Icons::audio_svgSize))
{
	Languages::getInstance();

	// Demo pattern (OpenGLDemo / OpenGLAppComponent): the GL-attached
	// component must be opaque so JUCE paints it (and its children) into
	// the cached framebuffer instead of leaving the window transparent.
	setOpaque(true);

	controlComponent->slider().addListener(this);
	controlComponent->playPauseButton().addListener(this);
	controlComponent->stopButton().addListener(this);
	controlComponent->fullscreenButton().addListener(this);
	controlComponent->menuButton().addListener(this);
	controlComponent->volumeButton().addListener(this);
	controlComponent->addMouseListener(this, true);
	controlComponent->setVisible(false);

	m_optionsMenu->asComponent()->addMouseListener(this, true);

    addChildComponent(*controlComponent);
    addChildComponent (m_optionsMenu->asComponent());
	setMenuTreeVisibleAndUpdateMenuButtonIcon(false);

	sliderUpdating = false;
	videoUpdating = false;


	//after set Size
	videoEngine = std::make_unique<MpvWrapper>();
	glInitialized = false;
	mpvInitialized = false;

	// NOTE: glContext is created/attached AFTER addToDesktop/setSize/setVisible
	// below. OpenGLContext::Attachment::canBeAttached requires a sized, showing
	// component with a peer; attaching earlier is a no-op and the GL context
	// (and thus newOpenGLContextCreated / videoEngine->init) never initialises.
	// Component painting must stay ENABLED: with it disabled JUCE skips
	// paintComponent()/drawComponentBuffer() in CachedImage::renderFrame, so the
	// 2D UI is never drawn into the GL framebuffer (the mpv variant is a regular
	// JUCE drawing managed by JUCE itself, unlike libvlc's own window).


	////////////////
	m_optionsMenu->setScaleComponent(this);
	controlComponent->setScaleComponent(this);
	m_fileMenu->setScaleComponent(this);


    defaultConstrainer.setMinimumSize (100, 100);
	addChildComponent (*(titleBar = std::make_unique<TitleComponent>(this, std::string("JuceVLC feat. mpv ")+videoEngine->getInfo())));
	titleBar->addMouseListener(this, true);
    addChildComponent (*(resizableBorder = std::make_unique<juce::ResizableBorderComponent>(this, &defaultConstrainer)));

	m_fastForwardKeyDown = KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey);
	if (m_fastForwardKeyDown)
	{
		m_fastForwardKeyPressTime = juce::Time::currentTimeMillis ();
	}
	addKeyListener(this);

    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

	m_videoPlayerEngine = std::make_unique<PlayerMenus>(videoEngine, this);

	addToDesktop(juce::ComponentPeer::windowAppearsOnTaskbar);

	setSize(800, 600);

	// Attach the GL context only now that the component is on the desktop,
	// sized and (below) visible, so Attachment::canBeAttached succeeds and
	// the native GL window/context is created. JUCE manages the framebuffer
	// itself; mpv renders into it via renderOpenGL (wid 0 / FBO mode).
	// invokeLater must exist BEFORE attachTo(): newOpenGLContextCreated()
	// fires synchronously during attachTo() and queues the deferred
	// initFromSettings()/mayOpen() work through it.
	invokeLater = std::make_unique<InvokeLater>();

	glContext = std::make_unique<juce::OpenGLContext>();
	glContext->setRenderer(this);
	glContext->setContinuousRepainting(true);
	glContext->setComponentPaintingEnabled(true);
	glContext->attachTo(*this);

	// NOTE: initFromSettings() and mayOpen() must NOT run here: mpv is not
	// initialized yet (init happens in newOpenGLContextCreated, on the render
	// thread). Commands issued before mpv_initialize() are silently dropped,
	// so a command-line file never plays and the window stays a black
	// frontpage. They are deferred to newOpenGLContextCreated() below.
	setupVolumeSlider(videoEngine->getVolume());

	m_optionsMenu->addRecentMenuItem("Menu", AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onOptionMenuRoot, m_videoPlayerEngine.get(), _1));
	m_optionsMenu->forceMenuRefresh();

	m_fileMenu->addRecentMenuItem(juce::String("JUCE + mpv ") + videoEngine->getInfo().c_str(), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		[this](auto& item){m_videoPlayerEngine->onFileMenuRoot( item, [this](auto& item, auto const& file){m_videoPlayerEngine->onMenuOpenFolder(item, file);});});
	m_fileMenu->forceMenuRefresh();

    addAndMakeVisible (m_fileMenu->asComponent());

	setVisible (true);

	if(!isFullScreen())
	{
		//default window size if windowed
		centreWithSize(800, 600);
	}

	// The GL render thread paints the component into a cached framebuffer
	// only for invalidated regions. The first paint can happen before the
	// menu children are sized/populated, leaving the cached framebuffer
	// black (paint() fills black when stopped). Force a full repaint now
	// that the component is visible and sized, so the frontpage menu
	// (folders / Settings / Exit) is drawn first.
	repaint();

	m_backgroundTasks.addTimeSliceClient(this);
	m_backgroundTasks.startThread();

	if(invokeLater)invokeLater->queuef(std::bind(&ControlComponent::hidePlayingControls,controlComponent.get()));

	// Store the command line; mayOpen() is called from newOpenGLContextCreated()
	// once mpv is initialized (see above).
	m_pendingCommandLine = commandLine;
}

VideoComponent::~VideoComponent()
{
	m_backgroundTasks.removeTimeSliceClient(this);
	m_backgroundTasks.stopThread(30000);//wait 30sec max!

	//prevent processing
	sliderUpdating = true;
	videoUpdating = true;

	Languages::getInstance().clear();

	setVisible(false);

	m_videoPlayerEngine->saveCurrentMediaTime();
	m_videoPlayerEngine.reset();

	invokeLater->close();
	invokeLater = nullptr;

	controlComponent->slider().removeListener(this);
	controlComponent->playPauseButton().removeListener(this);
	controlComponent->stopButton().removeListener(this);
	controlComponent = nullptr;
	m_optionsMenu = nullptr;
	if(glContext)
	{
		glContext->detach();
		glContext = nullptr;
	}
	videoEngine = nullptr;

	/////////////////////
	removeKeyListener(this);
	resizableBorder = nullptr;
	titleBar = nullptr;

	juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    // (the content component will be deleted automatically, so no need to do it here)

}


void VideoComponent::handleFullRelayout()
{
	if(invokeLater)invokeLater->queuef(std::bind<void>(&VideoComponent::resized, this));
}

void VideoComponent::handleControlRelayout()
{
	if(invokeLater)invokeLater->queuef(std::bind<void>(&VideoComponent::handleIdleTimeAndControlsVisibility, this));
}

void VideoComponent::closeFileMenu()
{
	if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::setMenuTreeVisibleAndUpdateMenuButtonIcon,this, false));
}

////////////////////////////////////////////////////////////
//
// BG thread
//
////////////////////////////////////////////////////////////

int VideoComponent::useTimeSlice()
{
	if(isFrontpageVisible() != m_fileMenu->isShown())
	{
		if(invokeLater)invokeLater->queuef([this]{this->m_fileMenu->setShown(isFrontpageVisible());});
	}
	return 100;//ms before next call
}

////////////////////////////////////////////////////////////
//
// GUI CALLBACKS
//
////////////////////////////////////////////////////////////

void VideoComponent::userTriedToCloseWindow()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}
bool VideoComponent::keyPressed (const juce::KeyPress& key,
                            juce::Component* /*originatingComponent*/)
{
	if(key.isKeyCurrentlyDown(juce::KeyPress::returnKey) && key.getModifiers().isAltDown())
	{
		if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::switchFullScreen,this));
		return true;
	}
	if(key.isKeyCurrentlyDown(juce::KeyPress::spaceKey))
	{
		return startFastForward();
	}
	if(key.isKeyCurrentlyDown(juce::KeyPress::leftKey))
	{
		rewindTime();
		return true;
	}
	if(key.isKeyCurrentlyDown(juce::KeyPress::rightKey))
	{
		advanceTime();
		return true;
	}
	if(key.isKeyCurrentlyDown(juce::KeyPress::escapeKey))
	{
		stop();
		return true;
	}
	return false;

}

bool VideoComponent::keyStateChanged (bool /*isKeyDown*/, juce::Component* /*originatingComponent*/)
{

	bool const spaceKeyDown = KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey);
	if (spaceKeyDown!=m_fastForwardKeyDown)
	{
		// event is relative to "space"
		if (spaceKeyDown)
		{
			// nothing on press, just record time
			m_fastForwardKeyPressTime = juce::Time::currentTimeMillis();
		}
		else
		{
			if ( ! stopFastForward()  )
			{
				switchPlayPause();
			}
		}
		m_fastForwardKeyDown = spaceKeyDown;
		return true;
	}
	return false;
}

bool VideoComponent::startFastForward()
{
	// fast forward key pressed while playing ?
	if (m_fastForwardKeyDown && videoEngine->isPlaying())
	{
		// for enough time ?
		auto const currentTimeMillis = juce::Time::currentTimeMillis();
		if ( (currentTimeMillis - m_fastForwardKeyPressTime) > FAST_FORWARD_ACTIVATION_TIME_MS)
		{
			// not already fast forwarding ?
			double const currentRate = videoEngine->getRate();
			if (FAST_FORWARD_RATE != currentRate)
			{
				m_fastForwardKeyPressTime = currentTimeMillis;
				m_rateBeforeFastForward = currentRate;
				videoEngine->setRate(FAST_FORWARD_RATE);
				return true;
			}
		}
	}
	return false;
}

bool VideoComponent::stopFastForward()
{
	// fast forward rate?
	double const currentRate = videoEngine->getRate();
	if (FAST_FORWARD_RATE == currentRate)
	{
		// previous rate was different ?
		if (currentRate != m_rateBeforeFastForward)
		{
			videoEngine->setRate(m_rateBeforeFastForward);
			return true;
		}
	}
	return false;
}

bool VideoComponent::isFullScreen()const
{
	return juce::Desktop::getInstance().getKioskModeComponent() == getTopLevelComponent();
}

void VideoComponent::switchPlayPause()
{
	if(videoEngine->isPlaying())
	{
		pause();
	}
	else if(videoEngine->isPaused())
	{
		play();
	}
}

void VideoComponent::setFullScreen(bool fs)
{
	//juce::Desktop::getInstance().setBailoutKioskOnFocusLost(false);
	juce::Desktop::getInstance().setKioskModeComponent (fs?getTopLevelComponent():nullptr);
	if(fs)
	{
		controlComponent->showFullscreenControls();
	}
	else
	{
		controlComponent->showWindowedControls();
		resized();
	}
	m_videoPlayerEngine->saveFullscreenState(fs);
}

void VideoComponent::switchFullScreen()
{
	setFullScreen(juce::Desktop::getInstance().getKioskModeComponent() == nullptr);
}
bool VideoComponent::isFrontpageVisible()
{
	return videoEngine->isStopped() && ! m_optionsMenu->isShown();
}

void VideoComponent::mouseMove (const juce::MouseEvent& e)
{
	m_canHideOSD = e.eventComponent == this;//cannot hide sub component while moving on sub component
	lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();

	if(e.eventComponent == &controlComponent->slider())
	{
		float min = controlComponent->slider().getPositionOfValue(controlComponent->slider().getMinimum());
		float w = controlComponent->slider().getPositionOfValue(controlComponent->slider().getMaximum()) - min;
		double mouseMoveValue = (e.x - min)/w;
		controlComponent->slider().setMouseOverTime(e.x, (juce::int64)(mouseMoveValue*videoEngine->GetLength()));
		//if(invokeLater)invokeLater->queuef(std::bind(&Component::repaint,std::ref(controlComponent->slider())));
	}
}

void VideoComponent::mouseExit (const juce::MouseEvent& e)
{
	if(e.eventComponent == &controlComponent->slider())
	{
		controlComponent->slider().resetMouseOverTime();
		//if(invokeLater)invokeLater->queuef(std::bind(&Component::repaint,std::ref(controlComponent->slider())));
	}
}

void VideoComponent::mouseDown (const juce::MouseEvent& e)
{
	if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::setAlpha,this, 1.f));

	//DBG ( "click " << e.eventComponent->getName() );
	if(e.eventComponent == this)
	{
		if( !isFrontpageVisible())
		{
			if(e.mods.isRightButtonDown())
			{
				//prevent m_optionsMenu to disappear too quickly
				m_canHideOSD = false;
				lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();

				if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::setMenuTreeVisibleAndUpdateMenuButtonIcon,this, true));
			}
			if(e.mods.isLeftButtonDown())
			{
				if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::setMenuTreeVisibleAndUpdateMenuButtonIcon,this, false));
			}
		}

	}
}

void VideoComponent::mouseWheelMove (const juce::MouseEvent& e,
                                const juce::MouseWheelDetails& /*wheel*/)
{
	if(e.eventComponent == this)
	{
	}
}
void VideoComponent::mouseDrag (const juce::MouseEvent& e)
{
	m_canHideOSD = e.eventComponent == this;//cannot hide sub component while dragging on sub component
	lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();

	if(e.eventComponent == this)
	{
	}
}
void VideoComponent::sliderValueChanged (juce::Slider* slider)
{
	if(videoEngine && (!videoUpdating) && slider == &controlComponent->slider())
	{
		sliderUpdating = true;
		videoEngine->SetTime((int64_t)(controlComponent->slider().getValue()*videoEngine->GetLength()/10000.));
		m_videoPlayerEngine->saveCurrentMediaTime();
		sliderUpdating =false;
	}
}

void VideoComponent::setMenuTreeVisibleAndUpdateMenuButtonIcon(bool visible)
{
	m_optionsMenu->setShown(visible);
	m_fileMenu->setShown(false);
	controlComponent->menuButton().setImages(m_optionsMenu->isShown()?openSettingsImage.get():settingsImage.get());
}

void VideoComponent::buttonClicked (juce::Button* button)
{
	if(!videoEngine)
	{
		return;
	}
	if(button == &controlComponent->playPauseButton())
	{
		if(videoEngine->isPaused())
		{
			videoEngine->play();
		}
		else
		{
			pause();
		}
	}
	else if(button == &controlComponent->stopButton())
	{
		stop();
	}
	else if(button == &controlComponent->fullscreenButton())
	{
		switchFullScreen();
	}
	else if(button == &controlComponent->menuButton())
	{
		setMenuTreeVisibleAndUpdateMenuButtonIcon(!m_optionsMenu->isShown());
	}
}

void VideoComponent::broughtToFront()
{
	juce::Component::broughtToFront();
}

////////////////////////////////////////////////////////////
//
// DISPLAY
//
////////////////////////////////////////////////////////////
void VideoComponent::paint (juce::Graphics& g)
{
	if(videoEngine && videoEngine->isStopped())
	{
		g.fillAll (juce::Colours::black);
	}
	else
	{
		// While playing, leave the video area transparent: JUCE's
		// drawComponentBuffer() blends the cached 2D buffer over the
		// framebuffer with GL_ONE_MINUS_SRC_ALPHA, so an opaque fill here
		// would cover the mpv frame drawn in renderOpenGL(). Transparent
		// pixels let the video show through; the control bar and menus are
		// painted by their own components on top.
		g.fillAll (juce::Colours::black.withAlpha(0.f));
	}
}

void VideoComponent::updateOptionMenuBounds()
{
	int w =  getWidth();
	int h =  getHeight();

	int optionItemHeight = m_optionsMenu->getItemHeight();
	int hMargin = (int)(optionItemHeight/2.);
	int optionPopupWidth = std::min(m_optionsMenu->preferredWidth(), w/2);
	int controlHeight = 3*(int)optionItemHeight;
	int optionHeight = std::min(h-controlHeight-hMargin, m_optionsMenu->preferredHeight());

	m_optionsMenu->asComponent()->setBounds (w-optionPopupWidth,h-optionHeight-controlHeight,optionPopupWidth, optionHeight);
}

void VideoComponent::updateSubComponentsBounds()
{
	updateOptionMenuBounds();

	int w =  getWidth();
	int h =  getHeight();

	int frontpageMargin = (int)m_optionsMenu->getItemHeight();
    m_fileMenu->asComponent()->setBounds (frontpageMargin, frontpageMargin, w-2*frontpageMargin, h-2*frontpageMargin);

	int controlHeight = 3*(int)m_optionsMenu->getItemHeight();
	controlComponent->setBounds (0, h-controlHeight, w, controlHeight);
}

void VideoComponent::resized()
{
	updateSubComponentsBounds();

    if (titleBar != nullptr)
    {
        titleBar->setVisible (m_optionsMenu->isShown() || !isFullScreen());
		titleBar->allowDrag(!isFullScreen());
		titleBar->setBounds(0, 0, getWidth(), (int)m_optionsMenu->getItemHeight());
		titleBar->toFront(false);
    }
    if (resizableBorder != nullptr)
    {
        resizableBorder->setVisible (! (isFullScreen() ));

        resizableBorder->setBorderThickness (juce::BorderSize<int> (2));
        resizableBorder->setSize (getWidth(), getHeight());
		resizableBorder->toFront(false);
    }

}


////////////////////////////////////////////////////////////
//
// MEDIA PLAYER METHODS
//
////////////////////////////////////////////////////////////
void VideoComponent::forceSetVideoTime(int64_t start)
{
	const int stepMs = 30;
	const int maxWaitMs = 750;
	for(int i= 0;i<maxWaitMs &&(videoEngine->GetTime()<start);i+=stepMs)
	{
		juce::Thread::sleep(stepMs);
	}
	videoEngine->SetTime(start);
}
void VideoComponent::forceSetVideoTime(std::string const& name)
{
	int time = m_videoPlayerEngine->getMediaSavedTime(name);
	if(time>0)
	{
		forceSetVideoTime(time*1000);
	}
}

void VideoComponent::play()
{
	if(!videoEngine)
	{
		return;
	}

	videoEngine->play();

}

void VideoComponent::pause()
{
	if(!videoEngine)
	{
		return;
	}
	m_videoPlayerEngine->saveCurrentMediaTime();
	videoEngine->Pause();
}

void VideoComponent::rewindTime ()
{
	if(!videoEngine)
	{
		return;
	}
	if(!videoUpdating)
	{
		sliderUpdating = true;
		videoEngine->SetTime(videoEngine->GetTime()-TIME_JUMP);
		sliderUpdating =false;
		lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();
		handleIdleTimeAndControlsVisibility();
	}
}

void VideoComponent::advanceTime ()
{
	if(!videoEngine)
	{
		return;
	}
	if(!videoUpdating)
	{
		sliderUpdating = true;
		videoEngine->SetTime(videoEngine->GetTime()+TIME_JUMP);
		sliderUpdating =false;
		lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();
		handleIdleTimeAndControlsVisibility();
	}
}

void VideoComponent::stop()
{
	if(!videoEngine)
	{
		return;
	}
	m_videoPlayerEngine->saveCurrentMediaTime(true);
	videoEngine->Stop();
	m_fileMenu->forceMenuRefresh();
}





////////////////////////////////////////////////////////////
///
// OpenGL render loop (replaces SetDisplayCallback/SetOutputWindow/
// SetBufferFormat). JUCE 7.0.9 has no OpenGLContext::getProcAddress;
// juce::OpenGLHelpers::getExtensionFunction (Windows: wglGetProcAddress)
// is the GLAddrLoadFunc loader for MpvWrapper::init.
///
////////////////////////////////////////////////////////////
void VideoComponent::newOpenGLContextCreated()
{
	if (!videoEngine || !glContext)
	{
		return;
	}
	// JUCE calls this on the render thread with the context already made active
	// (CachedImage::initialiseOnThread). Make it active explicitly so the GL
	// loader / getProcAddress fallback in MpvWrapper::init sees a current context.
	glContext->makeActive();
	glInitialized = true;
	if (mpvInitialized)
	{
		// Re-attach after a detach (e.g. visibility change): the mpv client
		// is already initialized; only re-enable rendering.
		return;
	}
	mpvInitialized = true;
	// wid 0: mpv render-context / FBO mode — JUCE owns the window and the GL
	// framebuffer; mpv renders into getFrameBufferID() from renderOpenGL.
	videoEngine->init(juce::OpenGLHelpers::getExtensionFunction, 0);
	// Now mpv is initialized: apply settings and open the command-line file.
	// (Must run on the message thread, not the render thread: use invokeLater.)
	if (invokeLater)
	{
		invokeLater->queuef([this]
		{
			m_videoPlayerEngine->initFromSettings();
			m_videoPlayerEngine->mayOpen(*m_fileMenu, m_pendingCommandLine);
		});
	}
	videoEngine->setWakeupCallback([this](MpvWrapper&)
	{
		if (glContext)
		{
			glContext->triggerRepaint();
		}
	});
	videoEngine->setUpdateCallback([this](MpvWrapper&)
	{
		if (glContext)
		{
			glContext->triggerRepaint();
		}
	});
	videoEngine->addEventListener(MPV_EVENT_FILE_LOADED, [this](void*)
	{
		if (invokeLater)
		{
			invokeLater->queuef(std::bind(&VideoComponent::vlcStarted, this));
		}
	});
	videoEngine->addEventListener(MPV_EVENT_END_FILE, [this](void*)
	{
		if (invokeLater)
		{
			invokeLater->queuef(std::bind(&VideoComponent::vlcStopped, this));
		}
	});
	videoEngine->addEventListener(MPV_EVENT_IDLE, [this](void*)
	{
		if (invokeLater)
		{
			invokeLater->queuef(std::bind(&VideoComponent::vlcStopped, this));
		}
	});
	videoEngine->addPropertyListener("time-pos", [this](double newTimeSeconds)
	{
		if (invokeLater)
		{
			invokeLater->queuef(std::bind(&VideoComponent::updateTimeAndSlider, this, static_cast<int64_t>(newTimeSeconds * 1000.0)));
		}
	});
	videoEngine->addPropertyListener("pause", [this](int paused)
	{
		if (invokeLater)
		{
			invokeLater->queuef(std::bind(paused ? &ControlComponent::showPausedControls
				: &ControlComponent::showPlayingControls, controlComponent.get()));
		}
	});
	// Step 10: MPV_EVENT_PROPERTY_CHANGE (event thread) -> InvokeLater
	// (message thread) -> forceMenuRefresh() on the open menu. The
	// options menu is the one holding the MPV inspector; refreshing it
	// re-runs the last menu action and re-reads live values. Guarded so
	// a destroyed VideoComponent never dereferences a dead menu.
	videoEngine->setPropertyChangeCallback([this](MpvWrapper&)
	{
		if (invokeLater && m_optionsMenu)
		{
			invokeLater->queuef([this]
			{
				if (m_optionsMenu)
					m_optionsMenu->forceMenuRefresh();
			});
		}
	});
}

void VideoComponent::renderOpenGL()
{
	static int dbgCount = 0;
	if (++dbgCount % 60 == 1)
		std::fprintf(stderr, "[dbg] renderOpenGL #%d playing=%d stopped=%d glInit=%d\n", dbgCount, videoEngine ? (int)videoEngine->playing() : -1, videoEngine ? (int)videoEngine->isStopped() : -1, (int)glInitialized);
	if (!videoEngine || !glContext || !glInitialized || videoEngine->isStopped())
	{
		return;
	}
	// Render every frame while playing: mpv_render_context_render() pulls a
	// new frame if one is available and redraws the previous frame otherwise,
	// so gating on mustRender() is unnecessary (and the update callback does
	// not reliably fire). JUCE calls renderOpenGL() before drawComponentBuffer(),
	// which blends the cached 2D buffer over the framebuffer with
	// GL_ONE_MINUS_SRC_ALPHA, so paint() must leave the video area transparent
	// (see VideoComponent::paint) for the mpv frame to show through.
	// Actual component size scaled by the render scale JUCE set for this
	// frame, and the framebuffer JUCE manages itself (Windows:
	// getFrameBufferID() == 0, the default window framebuffer).
	int w = (int)(getWidth() * glContext->getRenderingScale());
	int h = (int)(getHeight() * glContext->getRenderingScale());
	if (w > 0 && h > 0)
	{
		// Clip the GL buffer to the component bounds: set the viewport to
		// the component size before mpv draws, so the video cannot
		// spill over the desktop at screen size.
		juce::gl::glViewport(0, 0, w, h);
		videoEngine->render(w, h, (int)glContext->getFrameBufferID());
		videoEngine->frameFlipOccured();
	}
}

void VideoComponent::openGLContextClosing()
{
	// Only the GL context is closing; the mpv client stays initialized, so a
	// subsequent newOpenGLContextCreated() must not re-initialize it.
	glInitialized = false;
}

void VideoComponent::setupVolumeSlider(double value)
{
	controlComponent->setupVolumeSlider(
		std::bind<void>(&MpvWrapper::setVolume, videoEngine.get(), _1),value, 1., 200., .1);
}

////////////////////////////////////////////////////////////
//
// VLC CALLBACKS
//
////////////////////////////////////////////////////////////
void VideoComponent::vlcTimeChanged(int64_t newTime)
{
	if(!videoEngine)
	{
		return;
	}
	if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::updateTimeAndSlider,this, newTime));
}

void VideoComponent::updateTimeAndSlider(int64_t newTime)
{
	if(!sliderUpdating)
	{
		int64_t len = videoEngine->GetLength();

		videoUpdating = true;
		controlComponent->slider().setValue(newTime*10000./len, juce::sendNotificationSync);

		titleBar->setTime(newTime, len);
		controlComponent->setTime(::toString(newTime) + "/" + ::toString(len));
		if(invokeLater)invokeLater->queuef([this]{this->controlComponent->repaint();});
		videoUpdating =false;
	}
	handleIdleTimeAndControlsVisibility();
}

void VideoComponent::handleIdleTimeAndControlsVisibility()
{
	juce::int64 timeFromLastMouseMove = juce::Time::currentTimeMillis () - lastMouseMoveMovieTime;
	if(timeFromLastMouseMove<(DISAPEAR_DELAY_MS+DISAPEAR_SPEED_MS) || !m_canHideOSD)
	{
		if(timeFromLastMouseMove<DISAPEAR_DELAY_MS || !m_canHideOSD)
		{
			setAlpha(1.f);
		}
		else
		{
			setAlpha(1.f-(float)(timeFromLastMouseMove-DISAPEAR_DELAY_MS)/(float)DISAPEAR_SPEED_MS );
		}
		//DBG ( (long)timeFromLastMouseMove  << "->" << (long)timeFromLastMouseMove-DISAPEAR_DELAY_MS << "/" << DISAPEAR_SPEED_MS << "=" << getAlpha() );
		bool showControls = videoEngine->isPlaying() || videoEngine->isPaused();
		controlComponent->setVisible(showControls);
		titleBar->setVisible(showControls);
		titleBar->allowDrag(!isFullScreen());
	}
	else
	{
		//DBG ( (long)timeFromLastMouseMove  << "->" << (long)timeFromLastMouseMove-DISAPEAR_DELAY_MS << "/" << DISAPEAR_SPEED_MS << " -> hide() " );
		setMenuTreeVisibleAndUpdateMenuButtonIcon(false);
		controlComponent->setVisible(false);
		titleBar->setVisible(false);
	}
	if(m_videoPlayerEngine->isAutoSubtitlesHeight())
	{
		videoEngine->setVoutOptionInt(CONFIG_INT_OPTION_SUBTITLE_MARGIN, controlComponent->isVisible()?controlComponent->getHeight():0);
	}

}
void VideoComponent::vlcPaused()
{
	if(invokeLater)invokeLater->queuef(std::bind(&ControlComponent::showPausedControls,controlComponent.get()));
}
void VideoComponent::vlcStarted()
{
	titleBar->setTitle(juce::URL::removeEscapeChars(videoEngine->getCurrentPlayListItem().c_str()).toUTF8().getAddress());
	if(invokeLater)invokeLater->queuef(std::bind(&ControlComponent::showPlayingControls,controlComponent.get()));
	if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::startedSynchronous,this));
}
void VideoComponent::vlcStopped()
{
	titleBar->setTitle(std::string());
	if(invokeLater)invokeLater->queuef(std::bind(&ControlComponent::hidePlayingControls,controlComponent.get()));
	if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::stoppedSynchronous,this));
}

void VideoComponent::vlcPopupCallback(bool /*rightClick*/)
{
	// No mpv equivalent; mouse handling is done via JUCE mouse callbacks.
}
void VideoComponent::vlcFullScreenControlCallback()
{
}
void VideoComponent::vlcMouseMove(int /*x*/, int /*y*/, int /*button*/)
{
	m_canHideOSD = true;//can hide sub component while moving video
	bool controlsExpired = (juce::Time::currentTimeMillis () - lastMouseMoveMovieTime) - DISAPEAR_DELAY_MS - DISAPEAR_SPEED_MS > 0;
	lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();
	if(controlsExpired || videoEngine->isPaused())
	{
		//reactivateControls
		if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::handleIdleTimeAndControlsVisibility,this));
	}
}
void VideoComponent::vlcMouseClick(int /*x*/, int /*y*/, int button)
{
	lastMouseMoveMovieTime = juce::Time::currentTimeMillis ();

	switch(button)
	{
		case 1:
			if(invokeLater)invokeLater->queuef(std::bind(&VideoComponent::switchPlayPause, this));
		break;
		case 4:
			if(invokeLater)invokeLater->queuef([this]{this->setupVolumeSlider(videoEngine->getVolume()+VOLUME_SCROLL_STEP);});
		break;
		case 5:
			if(invokeLater)invokeLater->queuef([this]{this->setupVolumeSlider(videoEngine->getVolume()-VOLUME_SCROLL_STEP);});
		break;
	}
}

void VideoComponent::startedSynchronous()
{
	std::fprintf(stderr, "[dbg] startedSynchronous playing=%d stopped=%d\n", videoEngine ? (int)videoEngine->playing() : -1, videoEngine ? (int)videoEngine->isStopped() : -1);
	setAlpha(1.f);
	controlComponent->setVisible(true);
	// Hide the frontpage menu while playing; it is restored on stop.
	m_fileMenu->setShown(false);
	m_optionsMenu->setShown(false);
	resized();
	// Invalidate the cached 2D buffer so paint() switches to the transparent
	// video background (see VideoComponent::paint).
	repaint();
	m_videoPlayerEngine->initFromMediaDependantSettings();
}
void VideoComponent::stoppedSynchronous()
{
	m_videoPlayerEngine->saveCurrentMediaTime(true);
	setAlpha(1.f);
	setMenuTreeVisibleAndUpdateMenuButtonIcon(false);
	m_fileMenu->setShown(true);
	m_fileMenu->forceMenuRefresh();
	// Invalidate the cached 2D buffer so paint() switches back to the
	// opaque black frontpage background.
	repaint();
}
void VideoComponent::playPlayListItem(int index, std::string const& name)
{
	resized();
	videoEngine->playPlayListItem(index);
	forceSetVideoTime(name);
}

