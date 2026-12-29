
#include "PlayerMenus.h"
#include "Languages.h"
#include "FileSorter.h"
#include "Extensions.h"
#include "FileSorter.h"
#include <algorithm>
#include <cstring>
#include <set>
#include <format>
#include <functional>
#include <regex>
#include <variant>


#define MAX_SUBTITLE_ARCHIVE_SIZE 1024*1024
#define SUBTITLE_DOWNLOAD_TIMEOUT_MS 30000

#define SETTINGS_FULLSCREEN "SETTINGS_FULLSCREEN"
#define SETTINGS_CROP "SETTINGS_CROP"
#define SETTINGS_FONT_SIZE "SETTINGS_FONT_SIZE"
#define SETTINGS_LAST_OPEN_PATH "SETTINGS_LAST_OPEN_PATH"
#define SETTINGS_LANG "SETTINGS_LANG"
#define SETTINGS_AUTO_SUBTITLES_HEIGHT "SETTINGS_AUTO_SUBTITLES_HEIGHT"
#define SETTINGS_AUDIO_DEVICE "SETTINGS_AUDIO_DEVICE"
#define SETTINGS_AUDIO_OUTPUT "SETTINGS_AUDIO_OUTPUT"
#define SETTINGS_SORT_BY_DATE "SETTINGS_SORT_BY_DATE"
#define SETTINGS_GROUP_BY_TYPE "SETTINGS_GROUP_BY_TYPE"
#define SHORTCUTS_FILE "shortcuts.list"

#define MEDIA_TIMES_FILE "mediaTimes.xml"
#define MAX_MEDIA_TIME_IN_SETTINGS 100
#define MEDIA_END_DETECTION_RADIO 0.9

#define SETTINGS_SORT_BY_DATE_DEFAULT false
#define SETTINGS_GROUP_BY_TYPE_DEFAULT true


using namespace std::placeholders;

namespace
{
juce::PropertiesFile::Options options()
{
	juce::PropertiesFile::Options opts;
	opts.applicationName = "JucyVLC";
	opts.folderName = "JucyVLC";
	opts.commonToAllUsers = false;
	opts.filenameSuffix = "xml";
	opts.ignoreCaseOfKeyNames = true;
	opts.millisecondsBeforeSaving = 1000;
	opts.storageFormat = juce::PropertiesFile::storeAsXML;
	return opts;
}


class BackgoundUPNP : public juce::Thread
{
	juce::CriticalSection mutex;
	std::unique_ptr<VLCUPNPMediaList> mediaUPNPList;
public:
	BackgoundUPNP():juce::Thread("BackgoundUPNP")
	{
		startThread();
	}
	~BackgoundUPNP()
	{
		stopThread(2000);
	}
	void run()
	{
		VLCUPNPMediaList* built = new VLCUPNPMediaList();
		juce::CriticalSection::ScopedLockType l(mutex);
		mediaUPNPList.reset(built);
	}

	std::vector<std::pair<std::string, std::string> > getUPNPList(std::vector<std::string> const& path)
	{

		juce::CriticalSection::ScopedLockType l(mutex);
		if(mediaUPNPList)
		{
			return mediaUPNPList->getUPNPList(path);
		}
		return std::vector<std::pair<std::string, std::string> >();
	}
};

}
////////////////////////////////////////////////////////////
//
// MAIN COMPONENT
//
////////////////////////////////////////////////////////////
PlayerMenus::PlayerMenus(std::unique_ptr<MpvWrapper> const& videoEngine, ViewHandler* viewHandler)
	: videoEngine(videoEngine.get())
	, m_viewHandler(*viewHandler)
	, m_settings(juce::File::getCurrentWorkingDirectory().getChildFile("settings.xml"), options())
	, m_mpvSchema(*videoEngine)
	, m_autoSubtitlesHeight(true)
{
	Languages::getInstance();

	loadMediaTimesFromFile();
}

PlayerMenus::~PlayerMenus()
{
	Languages::getInstance().clear();

	saveCurrentMediaTime();
	saveMediaTimesToFile();

}

MpvWrapper& PlayerMenus::player()
{
	return *videoEngine;
}

bool PlayerMenus::isAutoSubtitlesHeight()const
{
	return m_autoSubtitlesHeight;
}

void PlayerMenus::saveFullscreenState(bool fs)
{

	m_settings.setValue(SETTINGS_FULLSCREEN, fs);
}

AbstractMenuItem::Icon PlayerMenus::getIcon(juce::String const& e)
{
	if(extensionMatch(Extensions::get().videoExtensions(), e))
	{
		return AbstractMenuItem::Icon::Display;
	}
	if(extensionMatch(Extensions::get().playlistExtensions(), e))
	{
		return AbstractMenuItem::Icon::File;
	}
	if(extensionMatch(Extensions::get().subtitlesExtensions(), e))
	{
		return AbstractMenuItem::Icon::Subtitles;
	}
	return AbstractMenuItem::Icon::File;
}
AbstractMenuItem::Icon PlayerMenus::getIcon(juce::File const& f)
{
	if(f.isDirectory())
	{
		return AbstractMenuItem::Icon::Folder;
	}
	return getIcon(f.getFileExtension());
}


////////////////////////////////////////////////////////////
//
// MENU TREE CALLBACKS
//
////////////////////////////////////////////////////////////

namespace{

juce::String name(juce::File const& file)
{
	juce::File p = file.getParentDirectory();
	return p.getFullPathName() == file.getFullPathName() ?(file.getFileName()+juce::String(" (")+file.getVolumeLabel()+juce::String(")")):file.getFileName();
}

}


void PlayerMenus::onFileMenuRoot(MenuComponentValue const& entry, FileMethod const& fileMethod)
{
	juce::String path = m_settings.getValue(SETTINGS_LAST_OPEN_PATH);
	juce::File f(path);

	onMenuListFavorites(entry, fileMethod);
	entry.menu().addMenuItem( TRANS("Settings"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onFileMenuSettings, this, _1), AbstractMenuItem::Icon::Settings);
	entry.menu().addMenuItem( TRANS("Exit"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuExit, this, _1), AbstractMenuItem::Icon::Exit);
}
void PlayerMenus::onFileMenuSettings(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("FullScreen"), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuFullscreen, this, _1, true), m_viewHandler.isFullScreen()?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("Windowed"), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuFullscreen, this, _1, false), m_viewHandler.isFullScreen()?AbstractMenuItem::Icon::None : AbstractMenuItem::Icon::Check);

	entry.menu().addMenuItem( TRANS("Language"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onLanguageOptions, this, _1), AbstractMenuItem::Icon::Subtitles);
	entry.menu().addMenuItem( TRANS("Menu font size"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onPlayerFonSize, this, _1), AbstractMenuItem::Icon::Size);
}

void PlayerMenus::onMenuLoadSubtitle(MenuComponentValue const& entry, FileMethod const& fileMethod)
{
	if(entry.value<MenuComponentValue::Back>())
	{
		listRootFiles(entry, fileMethod);
	}
	else
	{
		juce::String path = m_settings.getValue(SETTINGS_LAST_OPEN_PATH);
		juce::File f(path);
		listRecentPath(entry, fileMethod, f);
	}
}

void PlayerMenus::onMenuListRootFiles(MenuComponentValue const& entry, FileMethod const& fileMethod)
{
	listRootFiles(entry, fileMethod);
	entry.menu().addMenuItem( TRANS("UPNP videos..."), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuListUPNPFiles, this, _1, std::vector<std::string>()), AbstractMenuItem::Icon::None);
}

//include the dot
std::string getPathExtensionWithoutDot(std::string const& path)
{
	std::string::size_type p = path.find_last_of(".");
	if(p == std::string::npos)
	{
		return "";
	}
	return path.substr(p+1);
}

//include the dot
juce::String getPathExtensionWithoutDot(juce::String const& path)
{
	int p = path.lastIndexOf(".");
	if(p == -1)
	{
		return {};
	}
	return path.substring(p+1);
}

void PlayerMenus::onMenuListUPNPFiles(MenuComponentValue const& entry, std::vector<std::string> const& path)
{
	std::vector<std::pair<std::string, std::string> > list = mediaUPNPList->getUPNPList(path);
	for(std::vector<std::pair<std::string, std::string> >::const_iterator it = list.begin();it != list.end();++it)
	{
		if(std::string::npos == std::string(it->second).find("vlc://nop"))
		{
			entry.menu().addMenuItem( it->first.c_str(), AbstractMenuItem::EXECUTE_ONLY, std::bind(&PlayerMenus::onMenuOpenUnconditionnal, this, _1, juce::String::fromUTF8(it->second.c_str())), getIcon(getPathExtensionWithoutDot(it->first).c_str()));
		}
		else
		{
			std::vector<std::string> newPath(path);
			newPath.push_back(it->first);
			entry.menu().addMenuItem( it->first.c_str(), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuListUPNPFiles, this, _1, newPath), AbstractMenuItem::Icon::Folder);
		}
	}


}
void PlayerMenus::onMenuListFavorites(MenuComponentValue const& entry, FileMethod const& fileMethod)
{

	mayPurgeFavorites();

	entry.menu().addMenuItem( TRANS("All videos..."), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuListRootFiles, this, _1, fileMethod), AbstractMenuItem::Icon::Layer);

	listShortcuts(entry, fileMethod, m_shortcuts);
}

void PlayerMenus::mayPurgeFavorites()
{
	bool changed = false;
	juce::StringArray newShortcuts;
	for(int i=0;i<m_shortcuts.size();++i)
	{
		juce::File path(m_shortcuts[i]);
		if(path.getVolumeSerialNumber() == 0 || path.exists() )
		{
			//still exists or unkown
			newShortcuts.add(path.getFullPathName());
		}
		else
		{
			changed = true;
		}
	}

	if(changed)
	{
		m_shortcuts = newShortcuts;
		writeFavorites();
	}
}

void PlayerMenus::writeFavorites()
{
	juce::File shortcuts(juce::File::getCurrentWorkingDirectory().getChildFile(SHORTCUTS_FILE));
	m_shortcuts.removeDuplicates(true);
	m_shortcuts.removeEmptyStrings();
	shortcuts.replaceWithText(m_shortcuts.joinIntoString("\n"));
}

void PlayerMenus::onMenuAddFavorite(MenuComponentValue const&, juce::String const& path)
{
	m_shortcuts.add(path);
	writeFavorites();
}
void PlayerMenus::onMenuRemoveFavorite(MenuComponentValue const&, juce::String const& path)
{
	m_shortcuts.removeString(path);
	writeFavorites();
}

void PlayerMenus::onMenuOpenUnconditionnal (MenuComponentValue const&, juce::String const& path)
{
	m_viewHandler.closeFileMenu();
	appendAndPlay(path.toUTF8().getAddress());
}
void PlayerMenus::onMenuQueue (MenuComponentValue const&, juce::String const& path)
{
	m_viewHandler.closeFileMenu();
	videoEngine->addPlayListItem(path.toUTF8().getAddress());
}

void PlayerMenus::onMenuOpenFolder (MenuComponentValue const& entry, juce::File const& file)
{
	if(file.isDirectory())
	{
		m_settings.setValue(SETTINGS_LAST_OPEN_PATH, file.getFullPathName());

		//entry.menu().addMenuItem(TRANS("Play All"), AbstractMenuItem::EXECUTE_ONLY, std::bind(&PlayerMenus::onMenuOpenUnconditionnal, this, _1,
		//		file.getFullPathName()), AbstractMenuItem::Icon::PlayAll);
		//entry.menu().addMenuItem(TRANS("Add All"), AbstractMenuItem::EXECUTE_ONLY, std::bind(&PlayerMenus::onMenuQueue, this, _1,
		//		file.getFullPathName()), AbstractMenuItem::Icon::AddAll);entry.menu().addMenuItem(TRANS("Add All"), AbstractMenuItem::EXECUTE_ONLY, std::bind(&PlayerMenus::onMenuQueue, this, _1,
		entry.menu().addMenuItem(TRANS("Sorting..."), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuSortFilter, this, _1), AbstractMenuItem::Icon::None);

		listFiles(entry, file, std::bind(&PlayerMenus::onMenuOpenFile, this, _1, _2),
								std::bind(&PlayerMenus::onMenuOpenFolder, this, _1, _2));

		if(!m_shortcuts.contains(file.getFullPathName()))
		{
			entry.menu().addMenuItem(TRANS("Add to favorites"), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuAddFavorite, this, _1,
				file.getFullPathName()), AbstractMenuItem::Icon::FolderShortcutOutline);
		}
		else
		{
			entry.menu().addMenuItem(TRANS("Remove from favorites"), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRemoveFavorite, this, _1,
				file.getFullPathName()), AbstractMenuItem::Icon::FolderShortcut);
		}
		entry.menu().addMenuItem(TRANS("Explore folder"), AbstractMenuItem::EXECUTE_ONLY, [file](MenuComponentValue const&){file.revealToUser();}, AbstractMenuItem::Icon::None);
	}
}

void PlayerMenus::onMenuSortFilter (MenuComponentValue const& entry)
{
	bool const byDate = m_settings.getBoolValue(SETTINGS_SORT_BY_DATE, SETTINGS_SORT_BY_DATE_DEFAULT);
	entry.menu().addMenuItem( TRANS("Sort by name"), AbstractMenuItem::REFRESH_MENU,
		[this](MenuComponentValue const&)
		{
			m_settings.setValue(SETTINGS_SORT_BY_DATE, juce::var{false});
		},
		byDate?AbstractMenuItem::Icon::None : AbstractMenuItem::Icon::Check);
	entry.menu().addMenuItem( TRANS("Sort by date"), AbstractMenuItem::REFRESH_MENU,
		[this](MenuComponentValue const&)
		{
			m_settings.setValue(SETTINGS_SORT_BY_DATE, juce::var{true});
		},
		byDate?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("Group by type"), AbstractMenuItem::REFRESH_MENU,
		[this](MenuComponentValue const&)
		{
			m_settings.setValue(SETTINGS_GROUP_BY_TYPE, !m_settings.getBoolValue(SETTINGS_GROUP_BY_TYPE, SETTINGS_GROUP_BY_TYPE_DEFAULT));
		},
		m_settings.getBoolValue(SETTINGS_GROUP_BY_TYPE, SETTINGS_GROUP_BY_TYPE_DEFAULT)?AbstractMenuItem::Icon::ToggleOn:AbstractMenuItem::Icon::ToggleOff);

}

void PlayerMenus::onMenuOpenFile (MenuComponentValue const& entry, juce::File const& file)
{
	if(!file.isDirectory())
	{
		if(extensionMatch(Extensions::get().subtitlesExtensions(), file))
		{
			m_viewHandler.closeFileMenu();
			videoEngine->loadSubtitle(file.getFullPathName().toUTF8().getAddress());
		}
		else
		{
			onMenuOpenUnconditionnal(entry, file.getFullPathName());
		}
	}
}
void PlayerMenus::onVLCOptionIntSelect(MenuComponentValue const&, std::string const& name, int v)
{
	videoEngine->setConfigOptionInt(name.c_str(), v);
	m_settings.setValue(name.c_str(), (int)v);
}
void PlayerMenus::onVLCOptionIntListMenu(MenuComponentValue const& entry, std::string const& name)
{

	std::pair<int, std::vector<std::pair<int, std::string> > > res = videoEngine->getConfigOptionInfoInt(name.c_str());
	for(std::vector<std::pair<int, std::string> >::const_iterator it = res.second.begin();it != res.second.end();++it)
	{
		int const item = it->first;
		entry.menu().addMenuItem( TRANS(it->second.c_str()), AbstractMenuItem::REFRESH_MENU, [this, name, item](MenuComponentValue const&v){this->onVLCOptionIntSelect(v, name, item);}, item==videoEngine->getConfigOptionInt(name.c_str())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}

void PlayerMenus::onVLCOptionStringSelect(MenuComponentValue const&, std::string const& name, std::string const& v)
{
	videoEngine->setConfigOptionString(name.c_str(), v);
	m_settings.setValue(name.c_str(), juce::String(v.c_str()));
}
void PlayerMenus::onVLCOptionStringMenu (MenuComponentValue const& entry, std::string const& name)
{

	std::pair<std::string, std::vector<std::pair<std::string, std::string> > > res = videoEngine->getConfigOptionInfoString(name.c_str());
	for(std::vector<std::pair<std::string, std::string> >::const_iterator it = res.second.begin();it != res.second.end();++it)
	{
		entry.menu().addMenuItem( TRANS(it->second.c_str()), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onVLCOptionStringSelect, this, _1, name, it->first), it->first==videoEngine->getConfigOptionString(name.c_str())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}
void setVoutOptionInt(MpvWrapper * videoEngine, std::string option, double value)
{
	videoEngine->setVoutOptionInt(option.c_str(), (int)value);

}

void PlayerMenus::onMenuSubtitlePositionAutomaticMode(MenuComponentValue const&)
{

	m_autoSubtitlesHeight = true;
	m_settings.setValue(SETTINGS_AUTO_SUBTITLES_HEIGHT, true);

	m_viewHandler.handleControlRelayout();

}

void PlayerMenus::onMenuSubtitlePositionCustomMode(MenuComponentValue const& entry)
{

	if (m_autoSubtitlesHeight)
	{
		m_autoSubtitlesHeight = false;
		m_settings.setValue(SETTINGS_AUTO_SUBTITLES_HEIGHT, m_autoSubtitlesHeight);
	}

	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setVoutOptionInt(CONFIG_INT_OPTION_SUBTITLE_MARGIN, (int)*doublePtr);
	}

}
void PlayerMenus::onMenuSubtitlePosition(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("Automatic"), AbstractMenuItem::REFRESH_MENU,
		[this](MenuComponentValue const& entry){this->onMenuSubtitlePositionAutomaticMode(entry);},
		m_autoSubtitlesHeight?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	static constexpr int MAX_SUBTITLE_OFFSET = 4096;
	entry.menu().addMenuItem( TRANS("Custom"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		[this](MenuComponentValue const& entry){this->onMenuSubtitlePositionCustomMode(entry);},
		(!m_autoSubtitlesHeight)?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None,
		SettingSlider::Params{"", (double)videoEngine->getVoutOptionInt(CONFIG_INT_OPTION_SUBTITLE_MARGIN), 0., 0., MAX_SUBTITLE_OFFSET});

}
inline juce::Colour RGB2ARGB(int rgb)
{
    uint8 r = (uint8) (rgb >> 16);
    uint8 g = (uint8) (rgb >> 8);
    uint8 b = (uint8) (rgb);
	return juce::Colour::fromRGB(r, g, b);
}

inline int ARGB2RGB(juce::Colour const& c)
{
	juce::PixelARGB argb = c.getPixelARGB();
	return ((argb.getRed() << 16) | (argb.getGreen() << 8) | argb.getBlue())&0xFFFFFF;
}

struct PopupColourSelector final : public Component,
									private ChangeListener
{
	using Listener = std::function<void(juce::Colour const&)>;
	PopupColourSelector (const juce::Colour& colour, int width, int height,
							Listener const& listener)
		: selector(juce::ColourSelector::showColourspace)
		, m_listener (listener)
	{
		selector.setCurrentColour(colour);
		addAndMakeVisible (selector);
		selector.addChangeListener (this);
		setSize (width, height);
	}

	void resized() override
	{
		selector.setBounds (getLocalBounds());
	}

private:
	void changeListenerCallback (ChangeBroadcaster*) override
	{
		m_listener (selector.getCurrentColour());
		if(juce::CallOutBox* parent =dynamic_cast<juce::CallOutBox*>(getParentComponent()))
		{
			parent->dismiss();
		}
	}


	juce::ColourSelector selector;
	Listener m_listener;
};

void PlayerMenus:: onVLCOptionColor(MenuComponentValue const& entry, std::string attr)
{
	if ( juce::Colour const* colour = entry.value<juce::Colour>() )
	{
		int newCol = ARGB2RGB(*colour);
		videoEngine->setConfigOptionInt(attr.c_str(), newCol);
		m_settings.setValue(attr.c_str(), newCol);
	}
}


void PlayerMenus::onVLCOptionIntRangeMenu(MenuComponentValue const& entry, const char* attr)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		this->videoEngine->setConfigOptionInt(attr, (int)*doublePtr);
		this->m_settings.setValue(attr, (int)*doublePtr);
	}
}

void PlayerMenus::onMenuSubtitleSelectMenu(MenuComponentValue const& entry)
{
	std::vector<std::pair<int, std::string> > subs = videoEngine->getSubtitles();
	int current = videoEngine->getCurrentSubtitleIndex();
	if(!subs.empty())
	{
		for(std::vector<std::pair<int, std::string> >::const_iterator i = subs.begin();i != subs.end();++i)
		{
			entry.menu().addMenuItem( juce::String("> ") + i->second.c_str(),
                     AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSubtitleSelect, this, _1, i->first), i->first==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
		}
	}
	else
	{
		entry.menu().addMenuItem( juce::String::formatted(TRANS("No subtitles")), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSubtitleSelect, this, _1, -1), 0==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}
	entry.menu().addMenuItem( TRANS("Add..."), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onMenuLoadSubtitle, this, _1,
				  [this](auto& item, auto const& file){this->onMenuOpenSubtitleFolder(item, file);}), AbstractMenuItem::Icon::Folder);
	entry.menu().addMenuItem( TRANS("opensubtitles.org"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		[this](MenuComponentValue const& entry){this->onMenuSearchOpenSubtitlesSelectName(entry, juce::URL::removeEscapeChars(videoEngine->getCurrentPlayListItem().c_str()));},
		AbstractMenuItem::Icon::Download);

}

void PlayerMenus::onMenuSubtitleFontMenu(MenuComponentValue const& entry)
{

	auto addColorItem = [&](juce::String const& label, const char* vlcKey)
	{
		entry.menu().addMenuItem( label,
			AbstractMenuItem::STORE_AND_OPEN_COLOR,
			std::bind(&PlayerMenus::onVLCOptionColor, this, _1, std::string(vlcKey)),
			AbstractMenuItem::Icon::None, RGB2ARGB(videoEngine->getConfigOptionInt(vlcKey)));
	};
	auto addSliderItem = [&](juce::String const& label, const char* vlcKey, double defaultV, double min, double max)
	{
		entry.menu().addMenuItem( label,
			AbstractMenuItem::STORE_AND_OPEN_SLIDER,
			std::bind(&PlayerMenus::onVLCOptionIntRangeMenu, this, _1, vlcKey),
			AbstractMenuItem::Icon::None, SettingSlider::Params{"%.f", (double)videoEngine->getConfigOptionInt(vlcKey), defaultV, min, max});
	};

	entry.menu().addMenuItem( TRANS("Size"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onVLCOptionIntListMenu, this, _1, std::string(CONFIG_INT_OPTION_SUBTITLE_SIZE)),
		AbstractMenuItem::Icon::Size);
	addSliderItem( TRANS("Opacity"), CONFIG_INT_OPTION_SUBTITLE_OPACITY, 255, 0, 255);
	addColorItem( TRANS("Color"), CONFIG_COLOR_OPTION_SUBTITLE_COLOR);
	entry.menu().addMenuItem( TRANS("Outline"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCOptionIntListMenu, this, _1, std::string(CONFIG_INT_OPTION_SUBTITLE_OUTLINE_THICKNESS)));
	addSliderItem( TRANS("Outline opacity"), CONFIG_INT_OPTION_SUBTITLE_OUTLINE_OPACITY, 255, 0, 255);
	addColorItem( TRANS("Outline Color"), CONFIG_COLOR_OPTION_SUBTITLE_OUTLINE_COLOR);
	addSliderItem( TRANS("Background opacity"), CONFIG_INT_OPTION_SUBTITLE_BACKGROUND_OPACITY, 0, 0, 255);
	addColorItem( TRANS("Background Color"), CONFIG_COLOR_OPTION_SUBTITLE_BACKGROUND_COLOR);
	addSliderItem( TRANS("Shadow opacity"), CONFIG_INT_OPTION_SUBTITLE_SHADOW_OPACITY,0, 0, 255);
	addColorItem( TRANS("Shadow Color"), CONFIG_COLOR_OPTION_SUBTITLE_SHADOW_COLOR);

}

void PlayerMenus::onMenuSubtitleMenu(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("Select"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onMenuSubtitleSelectMenu, this, _1), AbstractMenuItem::Icon::Layer);

	entry.menu().addMenuItem( TRANS("Delay"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuShiftSubtitlesSlider, this, _1), AbstractMenuItem::Icon::HorizontalOffset,
		SettingSlider::Params{"%+.3fs", videoEngine->getSubtitleDelay()/1000000., 0., -2., 2., .01, 2.});

	entry.menu().addMenuItem( TRANS("Font"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuSubtitleFontMenu, this, _1),
		AbstractMenuItem::Icon::Font);

	entry.menu().addMenuItem( TRANS("Position"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuSubtitlePosition, this, _1),
		AbstractMenuItem::Icon::VerticalOffset);


}

template <typename Op>
void applyOnAllSubtitleLanguages(Op const& add)
{
	add("all","en","All");
	add("eng","en","English");
	add("alb","sq","Albanian");
	add("ara","ar","Arabic");
	add("arm","hy","Armenian");
	add("baq","eu","Basque");
	add("ben","bn","Bengali");
	add("bos","bs","Bosnian");
	add("pob","pb","Portuguese-BR");
	add("bre","br","Breton");
	add("bul","bg","Bulgarian");
	add("bur","my","Burmese");
	add("cat","ca","Catalan");
	add("chi","zh","Chinese");
	add("hrv","hr","Croatian");
	add("cze","cs","Czech");
	add("dan","da","Danish");
	add("dut","nl","Dutch");
	add("eng","en","English");
	add("epo","eo","Esperanto");
	add("est","et","Estonian");
	add("fin","fi","Finnish");
	add("fre","fr","French");
	add("glg","gl","Galician");
	add("geo","ka","Georgian");
	add("ger","de","German");
	add("ell","el","Greek");
	add("heb","he","Hebrew");
	add("hin","hi","Hindi");
	add("hun","hu","Hungarian");
	add("ice","is","Icelandic");
	add("ind","id","Indonesian");
	add("ita","it","Italian");
	add("jpn","ja","Japanese");
	add("kaz","kk","Kazakh");
	add("khm","km","Khmer");
	add("kor","ko","Korean");
	add("lav","lv","Latvian");
	add("lit","lt","Lithuanian");
	add("ltz","lb","Luxembourgish");
	add("mac","mk","Macedonian");
	add("may","ms","Malay");
	add("mal","ml","Malayalam");
	add("mon","mn","Mongolian");
	add("nor","no","Norwegian");
	add("oci","oc","Occitan");
	add("per","fa","Farsi");
	add("pol","pl","Polish");
	add("por","pt","Portuguese");
	add("rum","ro","Romanian");
	add("rus","ru","Russian");
	add("scc","sr","Serbian");
	add("sin","si","Sinhalese");
	add("slo","sk","Slovak");
	add("slv","sl","Slovenian");
	add("spa","es","Spanish");
	add("swa","sw","Swahili");
	add("swe","sv","Swedish");
	add("syr","","Syriac");
	add("tgl","tl","Tagalog");
	add("tam","ta","Tamil");
	add("tel","te","Telugu");
	add("tha","th","Thai");
	add("tur","tr","Turkish");
	add("ukr","uk","Ukrainian");
	add("urd","ur","Urdu");
	add("vie","vi","Vietnamese");
}

void PlayerMenus::onMenuSearchOpenSubtitlesSelectName(MenuComponentValue const& entry, juce::String const& movieNameQuery)
{
	juce::String movieName = movieNameQuery;
	entry.menu().addMenuItem( movieName, AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		[this, movieName](MenuComponentValue const& entry){this->onMenuSearchOpenSubtitlesSelectLanguage(entry, movieName);});

	juce::String separators = " +_.-";
	int index;
	while((index = movieName.lastIndexOfAnyOf(separators))>0)
	{
		movieName = movieName.substring(0, index);
		entry.menu().addMenuItem( movieName, AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[this, movieName](MenuComponentValue const& entry){this->onMenuSearchOpenSubtitlesSelectLanguage(entry, movieName);});
	}
}

void PlayerMenus::onMenuSearchOpenSubtitlesSelectLanguage(MenuComponentValue const& entry, juce::String const& movieNameQuery)
{
	juce::String movieName = movieNameQuery.replace("%", "%37");
	movieName = movieName.replace(" ", "+");
	movieName = movieName.replace("_", "+");
	movieName = movieName.replace(".", "+");
	movieName = movieName.replace("-", "+");
	applyOnAllSubtitleLanguages([&](const char* lang, const char* /*ui*/, const char* label)
	{
		entry.menu().addMenuItem( label, AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		  [this, lang, movieName](MenuComponentValue const& entry)
		  {
			this->onMenuListOpenSubtitles(entry,
				juce::String(std::format("/en/search2/sublanguageid-{}/moviename-{}/xml",
					lang,std::string(movieName.toUTF8().getAddress()) ).c_str()));
		});
	});
}

void PlayerMenus::onMenuListOpenSubtitles(MenuComponentValue const& entry, juce::String const& address)
{
	static const juce::String baseUrl = "http://www.opensubtitles.org";
	auto mayCompleteUrl = [](juce::String& url)
	{
		if(url.startsWith("/") || !url.startsWith("http"))
		{
			url = baseUrl + url;
		}
		return url;
	};
	juce::String urlStr = address;
	mayCompleteUrl(urlStr);
	juce::URL url = urlStr;
	if(std::unique_ptr<juce::InputStream> pIStream =
		url.createInputStream(juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress).
			withConnectionTimeoutMs (SUBTITLE_DOWNLOAD_TIMEOUT_MS)))
	{
		if(std::unique_ptr<juce::XmlElement> root = juce::XmlDocument::parse(pIStream->readEntireStreamAsString()))
		{
			if(juce::XmlElement* search = root->getChildByName("search"))
			{
				if(juce::XmlElement* results = search->getChildByName("results"))
				{
					if(juce::XmlElement* sub = results->getChildByName("subtitle"))
					{
						do
						{
							if(juce::XmlElement* id = sub->getChildByName("MovieID"))
							{
								juce::String downloadURL = id->getStringAttribute("Link");
								juce::String defaultName = sub->getChildElementAllSubText("MovieName", {});
								juce::String name = sub->getChildElementAllSubText("MovieReleaseName", defaultName);
								if(!name.isEmpty() && !downloadURL.isEmpty())
								{
									juce::String count = sub->getChildElementAllSubText("TotalSubs", {});
									if(!count.isEmpty())
									{
										name += juce::String(" (") + count + juce::String(")");
									}
									entry.menu().addMenuItem(name, AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
										std::bind(&PlayerMenus::onMenuListOpenSubtitles, this, _1, downloadURL));
								}
							}
							if(juce::XmlElement* id = sub->getChildByName("SeriesDownloadsCnt"))
							{
								juce::String downloadURL = id->getStringAttribute("LinkDownload");
								juce::String name = sub->getChildElementAllSubText("MovieName", {});
								if(!name.isEmpty() && !downloadURL.isEmpty())
								{
									juce::String s = sub->getChildElementAllSubText("SeriesSeason", {});
									if(!s.isEmpty())
									{
										name += juce::String(" S") + s;
									}
									juce::String e = sub->getChildElementAllSubText("SeriesEpisode", {});
									if(!e.isEmpty())
									{
										name += juce::String(" E") + e;
									}
									entry.menu().addMenuItem(name, AbstractMenuItem::EXECUTE_ONLY,
										std::bind(&PlayerMenus::onMenuDowloadOpenSubtitle, this, _1,  mayCompleteUrl(downloadURL)));
								}
							}
							if(juce::XmlElement* id = sub->getChildByName("IDSubtitle"))
							{
								juce::String downloadURL = id->getStringAttribute("LinkDownload");
								juce::String defaultName = sub->getChildElementAllSubText("MovieName", {});
								juce::String name = sub->getChildElementAllSubText("MovieReleaseName", defaultName);
								if(!name.isEmpty() && !downloadURL.isEmpty())
								{
									entry.menu().addMenuItem(name, AbstractMenuItem::EXECUTE_ONLY,
										std::bind(&PlayerMenus::onMenuDowloadOpenSubtitle, this, _1,  mayCompleteUrl(downloadURL)));
								}
							}

							sub = sub->getNextElement();
						}
						while(sub);
					}
				}
			}
		}
		//entry.menu().addMenuItem( TRANS("Manual search..."), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuSearchSubtitlesManually, this, _1, lang), AbstractMenuItem::Icon::Item);
		entry.menu().addMenuItem( TRANS("Retry..."), AbstractMenuItem::REFRESH_MENU,
			[this, urlStr](MenuComponentValue const& entry){this->onMenuListOpenSubtitles(entry, urlStr);});

	}
	else
	{
		entry.menu().addMenuItem( TRANS("Network error, Retry..."), AbstractMenuItem::REFRESH_MENU,
			[this, urlStr](MenuComponentValue const& entry){this->onMenuListOpenSubtitles(entry, urlStr);});
	}


}

struct ZipEntrySorter
{
	std::vector< std::set<juce::String> > priorityExtensions;
	ZipEntrySorter(std::set<juce::String> const& priorityExtensions_){priorityExtensions.push_back(priorityExtensions_);}
	ZipEntrySorter(std::vector< std::set<juce::String> > const& priorityExtensions_):priorityExtensions(priorityExtensions_) {}
	int rank(const juce::ZipFile::ZipEntry* f)
	{
		for(std::vector< std::set<juce::String> >::const_iterator it = priorityExtensions.begin();it != priorityExtensions.end();++it)
		{
			if(extensionMatch(*it, getPathExtensionWithoutDot(f->filename)))
			{
				return (it-priorityExtensions.begin());
			}
		}
		return priorityExtensions.size();
	}
	int compareElements(const juce::ZipFile::ZipEntry* some, const juce::ZipFile::ZipEntry* other)
	{
		int r1 = rank(some);
		int r2 = rank(other);
		if(r1 == r2)
		{
			return some->uncompressedSize - other->uncompressedSize;
		}
		return r1 - r2;
	}
};

void PlayerMenus::onMenuDowloadOpenSubtitle(MenuComponentValue const& entry, juce::String const& downloadUrl)
{
	juce::URL url(downloadUrl);


	juce::StringPairArray response;
	std::unique_ptr<juce::InputStream> pIStream(url.createInputStream(
			juce::URL::InputStreamOptions(
					juce::URL::ParameterHandling::inAddress).withConnectionTimeoutMs (SUBTITLE_DOWNLOAD_TIMEOUT_MS).withResponseHeaders(&response)));
	juce::StringArray const& headers = response.getAllKeys();
	juce::String fileName = downloadUrl.fromLastOccurrenceOf("/", false, false);
	for(int i=0;i<headers.size();++i)
	{
		juce::String const& h = headers[i];
		juce::String const& v = response[h];
		if(h.equalsIgnoreCase("Content-Disposition") && v.startsWith("attachment"))
		{
			fileName = v.fromLastOccurrenceOf("=", false, false);
			fileName = fileName.trimCharactersAtStart("\" ");
			fileName = fileName.trimCharactersAtEnd("\" ");
		}
	}
	if(pIStream.get())
	{
		juce::MemoryOutputStream memStream(10000);//10ko at least
		int written = memStream.writeFromInputStream(*pIStream, MAX_SUBTITLE_ARCHIVE_SIZE);
		if(written>0)
		{
			juce::String outPath = m_settings.getValue(SETTINGS_LAST_OPEN_PATH);


			juce::MemoryInputStream memInput(memStream.getData(), written, false);

			juce::ZipFile zip(memInput);
			if(zip.getNumEntries()==0)
			{
				juce::File out(outPath);
				out = out.getChildFile(fileName);
				juce::FileOutputStream outStream(out);
				if(outStream.openedOk())
				{
					memInput.setPosition(0);
					if(outStream.writeFromInputStream(memInput, written)>0)
					{
						onMenuOpenSubtitleFile(entry,out);
					}
				}
				return;
			}
			juce::Array<const juce::ZipFile::ZipEntry*> entries;
			for(int i=0;i<zip.getNumEntries();++i)
			{
				entries.add(zip.getEntry(i));
			}

			std::set<juce::String> subExtensions;
			EXTENSIONS_SUBTITLE([&subExtensions](const char* item){subExtensions.insert(item);});
			subExtensions.erase("txt");

			//txt is ambiguous ,lesser priority
			std::set<juce::String> txtExtension;
			txtExtension.insert("txt");

			std::vector< std::set<juce::String> > priorityExtensions;
			priorityExtensions.push_back(subExtensions);
			priorityExtensions.push_back(txtExtension);

			//find the subtitles based on extension/size
			ZipEntrySorter sorter(priorityExtensions);
			entries.sort(sorter);



			juce::Array<const juce::ZipFile::ZipEntry*> entriesToExtract;

			const juce::ZipFile::ZipEntry* supposedSubtitle = entries.getFirst();
			if(extensionMatch(subExtensions,juce::File(supposedSubtitle->filename)) || extensionMatch(txtExtension,juce::File(supposedSubtitle->filename)) )
            {
                entriesToExtract.add(supposedSubtitle);
            }
            else
            {
                //extract all
                for(int i=0;i<zip.getNumEntries();++i)
                {
                    entriesToExtract.add(zip.getEntry(i));
                }
            }

            juce::File out(outPath);
            for(int i=0;i<entriesToExtract.size();++i)
            {
                zip.uncompressEntry(zip.getIndexOfFileName(entriesToExtract[i]->filename), out, false);
            }

            if(entriesToExtract.size()==1)
            {
                onMenuOpenSubtitleFile(entry,out.getChildFile(entriesToExtract.getFirst()->filename));

            }
		}
	}
}
void PlayerMenus::onMenuSubtitleSelect(MenuComponentValue const&, int i)
{
	videoEngine->setSubtitleIndex(i);
}
void PlayerMenus::onMenuOpenSubtitleFolder (MenuComponentValue const& entry, juce::File const& file)
{
	if(file.isDirectory())
	{
		bool const byDate = m_settings.getBoolValue(SETTINGS_SORT_BY_DATE, SETTINGS_SORT_BY_DATE_DEFAULT);
		bool const groupByType = m_settings.getBoolValue(SETTINGS_GROUP_BY_TYPE, SETTINGS_GROUP_BY_TYPE_DEFAULT);

		juce::Array<juce::File> destArray;
		file.findChildFiles(destArray, juce::File::findDirectories|juce::File::ignoreHiddenFiles, false, "*");
		for(int i=0;i<destArray.size();++i)
		{
			juce::File const& file(destArray[i]);
			entry.menu().addMenuItem( name(file), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
				std::bind(&PlayerMenus::onMenuOpenSubtitleFolder, this, _1, file), AbstractMenuItem::Icon::Folder);
		}


		destArray.clear();
		file.findChildFiles(destArray, juce::File::findFiles|juce::File::ignoreHiddenFiles, false);
		FileSorter sorter(Extensions::get().subtitlesExtensions(), byDate, groupByType);
		destArray.sort(sorter);
		for(int i=0;i<destArray.size();++i)
		{
			juce::File const& file(destArray[i]);
			entry.menu().addMenuItem( name(file), AbstractMenuItem::EXECUTE_ONLY, std::bind(&PlayerMenus::onMenuOpenSubtitleFile, this, _1, file),
										extensionMatch(Extensions::get().subtitlesExtensions(), destArray[i])?AbstractMenuItem::Icon::Subtitles:AbstractMenuItem::Icon::None);
		}
	}
}
void PlayerMenus::onMenuOpenSubtitleFile (MenuComponentValue const&, juce::File const& file)
{
	if(!file.isDirectory())
	{
		videoEngine->loadSubtitle(file.getFullPathName().toUTF8().getAddress());
	}
}
void PlayerMenus::onMenuOpenPlaylist (MenuComponentValue const&, juce::File const&)
{
}

void PlayerMenus::onMenuCrop (MenuComponentValue const&, juce::String const& ratio)
{
	videoEngine->setAutoCrop(false);
	videoEngine->setCrop(std::string(ratio.getCharPointer().getAddress()));

	m_settings.setValue(SETTINGS_CROP, ratio);

}
void PlayerMenus::onMenuAutoCrop (MenuComponentValue const&)
{
	videoEngine->setAutoCrop(true);
}
void PlayerMenus::onMenuCropList (MenuComponentValue const& entry)
{
	//entry.menu().addMenuItem( TRANS("Auto"), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuAutoCrop, this, _1), vlc->isAutoCrop()?AbstractMenuItem::Icon::Item : AbstractMenuItem::Icon::None);
	std::string current = videoEngine->getCrop();
	std::vector<std::string> list = videoEngine->getCropList();
	for(std::vector<std::string>::const_iterator it = list.begin();it != list.end();++it)
	{
		juce::String ratio(it->c_str());
		entry.menu().addMenuItem( ratio.isEmpty()?TRANS("Original"):ratio, AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuCrop, this, _1, ratio), *it==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}
void PlayerMenus::onMenuRate (MenuComponentValue const&, double rate)
{
	videoEngine->setRate(rate);

}
void PlayerMenus::onMenuCustomRate (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setRate(*doublePtr);
	}
}
void PlayerMenus::onMenuRateListAndSlider (MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( "25%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 25.), 25==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "50%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 50.), 50==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "75%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 75.), 75==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "100%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 100.), 100==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "125%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 125.), 125==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "150%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 150.), 150==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "175%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 175.), 175==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "200%", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuRate, this, _1, 200.), 200==(int)(videoEngine->getRate())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "Custom", AbstractMenuItem::STORE_AND_OPEN_SLIDER, std::bind(&PlayerMenus::onMenuCustomRate, this, _1),
		AbstractMenuItem::Icon::None, SettingSlider::Params{"%.f%%", videoEngine->getRate(), 100., 25., 400., 5.});


}
void PlayerMenus::onMenuShiftAudio(double s)
{
	videoEngine->setAudioDelay((int64_t)(s*1000000.));
}
void PlayerMenus::onMenuShiftAudioSlider(MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setAudioDelay((int64_t)(*doublePtr*1000000.));
	}
}
void PlayerMenus::onMenuShiftSubtitles(double s)
{
	videoEngine->setSubtitleDelay((int64_t)(s*1000000.));
}
void PlayerMenus::onMenuShiftSubtitlesSlider(MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setSubtitleDelay((int64_t)(*doublePtr*1000000.));
	}
}

void PlayerMenus::onVLCAoutStringSelect(MenuComponentValue const&, std::string const& filter, std::string const& name, std::string const& v)
{
	videoEngine->setAoutFilterOptionString(name.c_str(), filter, v);
	m_settings.setValue(name.c_str(), v.c_str());
}
void PlayerMenus::onVLCAoutStringSelectListMenu(MenuComponentValue const& entry, std::string const& filter, std::string const& name)
{
	std::string current = videoEngine->getAoutFilterOptionString(name.c_str());
	entry.menu().addMenuItem( TRANS("Disable"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&PlayerMenus::onVLCAoutStringSelect, this, _1, filter, name, std::string("")),
		current.empty()?AbstractMenuItem::Icon::ToggleOn:AbstractMenuItem::Icon::ToggleOff);

	std::pair<std::string, std::vector<std::pair<std::string, std::string> > > res = videoEngine->getConfigOptionInfoString(name.c_str());
	for(std::vector<std::pair<std::string, std::string> >::const_iterator it = res.second.begin();it != res.second.end();++it)
	{
		entry.menu().addMenuItem( TRANS(it->second.c_str()), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onVLCAoutStringSelect, this, _1, filter, name, it->first), it->first==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}

void PlayerMenus::onMenuFullscreen(MenuComponentValue const&, bool fs)
{
	m_viewHandler.setFullScreen(fs);

}

void PlayerMenus::onMenuAudioTrack (MenuComponentValue const&, int id)
{
	videoEngine->setAudioTrack(id);

}
void PlayerMenus::onMenuAudioTrackList (MenuComponentValue const& entry)
{
	int current = videoEngine->getAudioTrack();
	std::vector<std::pair<int, std::string> > list = videoEngine->getAudioTrackList();
	for(std::vector<std::pair<int, std::string> >::const_iterator it = list.begin();it != list.end();++it)
	{
		entry.menu().addMenuItem(it->second.c_str(), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuAudioTrack, this, _1, it->first), it->first==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}

void PlayerMenus::onMenuVideoTrack (MenuComponentValue const&, int id)
{
	videoEngine->setVideoTrack(id);
}
void PlayerMenus::onMenuVideoTrackList (MenuComponentValue const& entry)
{
	int current = videoEngine->getVideoTrack();
	std::vector<std::pair<int, std::string> > list = videoEngine->getVideoTrackList();
	for(std::vector<std::pair<int, std::string> >::const_iterator it = list.begin();it != list.end();++it)
	{
		entry.menu().addMenuItem(it->second.c_str(), AbstractMenuItem::REFRESH_MENU,
			std::bind(&PlayerMenus::onMenuVideoTrack, this, _1, it->first),
			it->first==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}
}
void PlayerMenus::onVLCAudioChannelSelect(MenuComponentValue const& entry)
{
	MpvWrapper::AudioChannel c = videoEngine->getAudioChannel();

	entry.menu().addMenuItem(TRANS("Stereo"), AbstractMenuItem::REFRESH_MENU, std::bind(&MpvWrapper::setAudioChannel, videoEngine, MpvWrapper::MpvWrapperAudioChannel_Stereo), c==MpvWrapper::MpvWrapperAudioChannel_Stereo?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem(TRANS("Reverse"), AbstractMenuItem::REFRESH_MENU, std::bind(&MpvWrapper::setAudioChannel, videoEngine, MpvWrapper::MpvWrapperAudioChannel_RStereo), c==MpvWrapper::MpvWrapperAudioChannel_RStereo?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem(TRANS("Left"), AbstractMenuItem::REFRESH_MENU, std::bind(&MpvWrapper::setAudioChannel, videoEngine, MpvWrapper::MpvWrapperAudioChannel_Left), c==MpvWrapper::MpvWrapperAudioChannel_Left?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem(TRANS("Right"), AbstractMenuItem::REFRESH_MENU, std::bind(&MpvWrapper::setAudioChannel, videoEngine, MpvWrapper::MpvWrapperAudioChannel_Right), c==MpvWrapper::MpvWrapperAudioChannel_Right?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem(TRANS("Dolby"), AbstractMenuItem::REFRESH_MENU, std::bind(&MpvWrapper::setAudioChannel, videoEngine, MpvWrapper::MpvWrapperAudioChannel_Dolbys), c==MpvWrapper::MpvWrapperAudioChannel_Dolbys?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);

}

void PlayerMenus::onVLCAudioOutputDeviceSelect(MenuComponentValue const&, std::string const& output, std::string const& device)
{
	videoEngine->setAudioOutputDevice(output, device);
	m_settings.setValue(SETTINGS_AUDIO_OUTPUT, juce::String(output.c_str()));
	m_settings.setValue(SETTINGS_AUDIO_DEVICE, juce::String(device.c_str()));

}
void PlayerMenus::onVLCAudioOutputSelect(MenuComponentValue const& entry, std::string const& output, std::vector< std::pair<std::string, std::string> > const& list)
{
	for(std::vector< std::pair<std::string, std::string> >::const_iterator it = list.begin();it != list.end();++it)
	{
		bool selected = m_settings.getValue(SETTINGS_AUDIO_DEVICE)==juce::String(it->second.c_str());
		entry.menu().addMenuItem(it->first, AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onVLCAudioOutputDeviceSelect, this, _1, output, it->second), selected?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}
void PlayerMenus::onVLCAudioOutputList(MenuComponentValue const& entry)
{
	std::vector< std::pair< std::pair<std::string, std::string>, std::vector< std::pair<std::string, std::string> > > > list = videoEngine->getAudioOutputList();

	if(list.size() == 1)
	{
		onVLCAudioOutputSelect(entry, list.front().first.second, list.front().second);
	}
	else
	{
		for(std::vector< std::pair< std::pair<std::string, std::string>, std::vector< std::pair<std::string, std::string> > > >::const_iterator it = list.begin();it != list.end();++it)
		{
			bool selected = m_settings.getValue(SETTINGS_AUDIO_OUTPUT)==juce::String(it->first.second.c_str());
			entry.menu().addMenuItem(it->first.first, AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCAudioOutputSelect, this, _1, it->first.second, it->second), selected?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
		}
	}
}
void PlayerMenus::onMenuSoundOptions(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("Delay"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuShiftAudioSlider, this, _1),
		AbstractMenuItem::Icon::HorizontalOffset,
		SettingSlider::Params{"%+.3fs", videoEngine->getAudioDelay()/1000000., 0., -2., 2., .01, 2.});
#ifdef AOUT_FILTER_EQUALIZER
	entry.menu().addMenuItem( TRANS("Equalizer"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onVLCAoutStringSelectListMenu, this, _1, std::string(AOUT_FILTER_EQUALIZER), std::string(CONFIG_STRING_OPTION_AUDIO_EQUALIZER_PRESET)),
		AbstractMenuItem::Icon::Sliders);
#endif
	entry.menu().addMenuItem( TRANS("Select Track"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onMenuAudioTrackList, this, _1), AbstractMenuItem::Icon::Layer);
	bool currentStatus=videoEngine->getConfigOptionBool(CONFIG_STRING_OPTION_AUDIO_OUT);
	entry.menu().addMenuItem( currentStatus?TRANS("Disable"):TRANS("Enable"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&MpvWrapper::setConfigOptionBool, videoEngine, CONFIG_STRING_OPTION_AUDIO_OUT, !currentStatus),
		currentStatus?AbstractMenuItem::Icon::ToggleOn:AbstractMenuItem::Icon::ToggleOff);
	entry.menu().addMenuItem( TRANS("Channel"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCAudioChannelSelect, this, _1));
	entry.menu().addMenuItem( TRANS("Output"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCAudioOutputList, this, _1));
//	entry.menu().addMenuItem( TRANS("Audio visu."), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCOptionStringMenu, this, _1, std::string(CONFIG_STRING_OPTION_AUDIO_VISUAL)));

}

void PlayerMenus::onMenuSetAspectRatio(MenuComponentValue const&, juce::String const& ratio)
{
		videoEngine->setAspect(ratio.getCharPointer().getAddress());

}
void PlayerMenus::onMenuRatio(MenuComponentValue const& entry)
{
		std::string current = videoEngine->getAspect();

	entry.menu().addMenuItem( TRANS("Original"), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("")), current==""?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "1:1", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("1:1")), current=="1:1"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "4:3", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("4:3")), current=="4:3"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "16:10", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("16:10")), current=="16:10"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "16:9", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("16:9")), current=="16:9"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "2.21:1", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("2.21:1")), current=="2.21:1"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "2.35:1", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("2.35:1")), current=="2.35:1"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "2.39:1", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("2.39:1")), current=="2.39:1"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( "5:4", AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onMenuSetAspectRatio, this, _1, juce::String("5:4")), current=="5:4"?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);


}

void PlayerMenus::onMenuVideoAdjustOptions(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( videoEngine->getVideoAdjust()?TRANS("Disable"):TRANS("Enable"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&PlayerMenus::onMenuVideoAdjust, this, _1),
		videoEngine->getVideoAdjust()?AbstractMenuItem::Icon::ToggleOn:AbstractMenuItem::Icon::ToggleOff);
	entry.menu().addMenuItem( TRANS("Contrast"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuVideoContrast, this, _1), AbstractMenuItem::Icon::None,
		SettingSlider::Params{"%.2f", videoEngine->getVideoContrast(), 1., 0., 2., .01});
	entry.menu().addMenuItem( TRANS("Brightness"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuVideoBrightness, this, _1), AbstractMenuItem::Icon::None,
		SettingSlider::Params{"%.2f", videoEngine->getVideoBrightness(), 1., 0., 2., .01});
	entry.menu().addMenuItem( TRANS("Saturation"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuVideoSaturation, this, _1), AbstractMenuItem::Icon::None,
		SettingSlider::Params{"%.2f", videoEngine->getVideoSaturation(), 1., 0., 2., .01});
	entry.menu().addMenuItem( TRANS("Hue"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuVideoHue, this, _1), AbstractMenuItem::Icon::None,
		SettingSlider::Params{"", videoEngine->getVideoHue(), 0., 0., 256.});
	entry.menu().addMenuItem( TRANS("Gamma"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuVideoGamma, this, _1), AbstractMenuItem::Icon::None,
		SettingSlider::Params{"%.2f", videoEngine->getVideoGamma(), 1., 0., 2., .01});

}

void PlayerMenus::onMenuVideoAdjust (MenuComponentValue const&)
{
	videoEngine->setVideoAdjust(!videoEngine->getVideoAdjust());

}

void PlayerMenus::onMenuVideoContrast (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setVideoAdjust(true);
		videoEngine->setVideoContrast(*doublePtr);
	}
}
void  PlayerMenus::onMenuVideoBrightness (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setVideoAdjust(true);
		videoEngine->setVideoBrightness(*doublePtr);
	}
}
void  PlayerMenus::onMenuVideoHue (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setVideoAdjust(true);
		videoEngine->setVideoHue(*doublePtr);
	}
}
void  PlayerMenus::onMenuVideoSaturation (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setVideoAdjust(true);
		videoEngine->setVideoSaturation(*doublePtr);
	}
}
void  PlayerMenus::onMenuVideoGamma (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setVideoAdjust(true);
		videoEngine->setVideoGamma(*doublePtr);
	}
}

void  PlayerMenus::onMenuZoomSlider (MenuComponentValue const& entry)
{
	if ( double const* doublePtr = entry.value<double>() )
	{
		videoEngine->setScale(*doublePtr);
	}
}

void PlayerMenus::onMenuVideoOptions(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("Crop"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onMenuCropList, this, _1), AbstractMenuItem::Icon::Crop);
	entry.menu().addMenuItem( TRANS("Scale"), AbstractMenuItem::STORE_AND_OPEN_SLIDER,
		std::bind(&PlayerMenus::onMenuZoomSlider, this, _1), AbstractMenuItem::Icon::Size,
		SettingSlider::Params{"%.f%%", videoEngine->getScale(), 100., 25., 400.});
	entry.menu().addMenuItem( TRANS("Aspect Ratio"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuRatio, this, _1),
		AbstractMenuItem::Icon::AspectRatio);
	entry.menu().addMenuItem( TRANS("Select Track"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuVideoTrackList, this, _1), AbstractMenuItem::Icon::Layer);
	entry.menu().addMenuItem( TRANS("Adjust"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuVideoAdjustOptions, this, _1), AbstractMenuItem::Icon::Sliders);
//entry.menu().addMenuItem( TRANS("Quality"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCOptionIntListMenu, this, _1, std::string(CONFIG_INT_OPTION_VIDEO_QUALITY)));
	entry.menu().addMenuItem( TRANS("Deinterlace"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCOptionIntListMenu, this, _1, std::string(CONFIG_INT_OPTION_VIDEO_DEINTERLACE)));
	entry.menu().addMenuItem( TRANS("Deint. mode"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onVLCOptionStringMenu, this, _1, std::string(CONFIG_STRING_OPTION_VIDEO_DEINTERLACE_MODE)));

}
void PlayerMenus::onMenuExit(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("Confirm Exit"), AbstractMenuItem::EXECUTE_ONLY, std::bind(&PlayerMenus::onMenuExitConfirmation, this, _1), AbstractMenuItem::Icon::Exit);
}

void PlayerMenus::onMenuExitConfirmation(MenuComponentValue const&)
{
	saveCurrentMediaTime();
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

void PlayerMenus::onPlaylistItem(MenuComponentValue const&, int index)
{
	saveCurrentMediaTime();

	std::string name;
	try
	{
		std::vector<std::string > list = videoEngine->getCurrentPlayList();
		name = list.at(index);
	}
	catch(std::exception const& )
	{
	}

	m_viewHandler.playPlayListItem(index, name);
}

void PlayerMenus::appendAndPlay(std::string const& path)
{
	std::fprintf(stderr, "[dbg] appendAndPlay path='%s'\n", path.c_str());
	saveCurrentMediaTime();

	if(!videoEngine)
	{
		return;
	}
	std::string::size_type i = path.find_last_of("/\\");
	std::string name =  i == std::string::npos ? path : path.substr(i+1);

	int index = videoEngine->addPlayListItem(path);
	m_viewHandler.playPlayListItem(index, name);
}

void PlayerMenus::onShowPlaylist(MenuComponentValue const& entry)
{
	int current = videoEngine->getCurrentPlayListItemIndex ();
	std::vector<std::string > list = videoEngine->getCurrentPlayList();
	int i=0;
	for(std::vector< std::string >::const_iterator it = list.begin();it != list.end();++it)
	{
		entry.menu().addMenuItem(juce::CharPointer_UTF8(it->c_str()), AbstractMenuItem::REFRESH_MENU, std::bind(&PlayerMenus::onPlaylistItem, this, _1, i), i==current?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
		++i;
	}
}
void PlayerMenus::onLanguageSelect(MenuComponentValue const&, std::string const& lang)
{
	Languages::getInstance().setCurrentLanguage(lang);

	m_settings.setValue(SETTINGS_LANG, lang.c_str());
}
void PlayerMenus::onLanguageOptions(MenuComponentValue const& entry)
{
	std::vector< std::string > list = Languages::getInstance().getLanguages();
	for(std::vector< std::string >::const_iterator it = list.begin();it != list.end();++it)
	{
		entry.menu().addMenuItem(it->c_str(), AbstractMenuItem::REFRESH_MENU,
			std::bind(&PlayerMenus::onLanguageSelect, this, _1, *it),
			(*it==Languages::getInstance().getCurrentLanguage())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}
}
void PlayerMenus::onSetPlayerFonSize(MenuComponentValue const&, int size)
{
	AppProportionnalComponent::setItemHeightPercentageRelativeToScreen(size);

	m_settings.setValue(SETTINGS_FONT_SIZE, size);

	m_viewHandler.handleFullRelayout();
}
void PlayerMenus::onPlayerFonSize(MenuComponentValue const& entry)
{
	for(int i=50;i<=175;i+=25)
	{
		entry.menu().addMenuItem( juce::String::formatted("%d%%", i), AbstractMenuItem::REFRESH_MENU,
			std::bind(&PlayerMenus::onSetPlayerFonSize, this, _1, i),
			i==(AppProportionnalComponent::getItemHeightPercentageRelativeToScreen())?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	}

}

void PlayerMenus::onSetVLCOptionInt(MenuComponentValue const&, std::string const& name, int enable)
{
	videoEngine->setConfigOptionInt(name.c_str(), enable);

	m_settings.setValue(name.c_str(), enable);

}
void PlayerMenus::onSetVLCOption(MenuComponentValue const&, std::string const& name, bool enable)
{
	videoEngine->setConfigOptionBool(name.c_str(), enable);

	m_settings.setValue(name.c_str(), enable);

}
void PlayerMenus::onPlayerOptions(MenuComponentValue const& entry)
{
	entry.menu().addMenuItem( TRANS("Speed"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onMenuRateListAndSlider, this, _1), AbstractMenuItem::Icon::FastForward);
	entry.menu().addMenuItem( TRANS("FullScreen"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&PlayerMenus::onMenuFullscreen, this, _1, true),
		m_viewHandler.isFullScreen()?AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("Windowed"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&PlayerMenus::onMenuFullscreen, this, _1, false),
		m_viewHandler.isFullScreen()?AbstractMenuItem::Icon::None : AbstractMenuItem::Icon::Check);

	entry.menu().addMenuItem( TRANS("Language"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onLanguageOptions, this, _1),
		AbstractMenuItem::Icon::Subtitles);
	entry.menu().addMenuItem( TRANS("Menu font size"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onPlayerFonSize, this, _1),
		AbstractMenuItem::Icon::Size);

	entry.menu().addMenuItem( TRANS("Hardware"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&PlayerMenus::onSetVLCOption, this, _1, std::string(CONFIG_BOOL_OPTION_HARDWARE), true),
		videoEngine->getConfigOptionBool(CONFIG_BOOL_OPTION_HARDWARE)? AbstractMenuItem::Icon::Check : AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("No hardware"), AbstractMenuItem::REFRESH_MENU,
		std::bind(&PlayerMenus::onSetVLCOption, this, _1, std::string(CONFIG_BOOL_OPTION_HARDWARE), false),
		videoEngine->getConfigOptionBool(CONFIG_BOOL_OPTION_HARDWARE)? AbstractMenuItem::Icon::None :AbstractMenuItem::Icon::Check);

	entry.menu().addMenuItem( TRANS("Exit"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
		std::bind(&PlayerMenus::onMenuExit, this, _1), AbstractMenuItem::Icon::Exit);

}
void PlayerMenus::onOptionMenuRoot(MenuComponentValue const& entry)
{
	// TODO is it usefull for binge watching? entry.menu().addMenuItem( TRANS("Now playing"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onShowPlaylist, this, _1), AbstractMenuItem::Icon::Folder);
	entry.menu().addMenuItem( TRANS("Subtitles"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuSubtitleMenu, this, _1), AbstractMenuItem::Icon::Subtitles);
	entry.menu().addMenuItem( TRANS("Sound"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuSoundOptions, this, _1), AbstractMenuItem::Icon::Audio);
	entry.menu().addMenuItem( TRANS("Video"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMenuVideoOptions, this, _1), AbstractMenuItem::Icon::Display);
	entry.menu().addMenuItem( TRANS("Player"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onPlayerOptions, this, _1), AbstractMenuItem::Icon::Settings);
	entry.menu().addMenuItem( TRANS("MPV"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMpvMenuRoot, this, _1), AbstractMenuItem::Icon::Sliders);

}
void PlayerMenus::onMpvMenuRoot(MenuComponentValue const& entry)
{
	// Re-query command-list / property-list / option-list / input-bindings
	// on open (cheap, no file I/O); the cache is left untouched on failure.
	m_mpvSchema.refresh();

	entry.menu().addMenuItem( TRANS("Commands"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMpvCommands, this, _1), AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("Properties"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMpvProperties, this, _1), AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("Options"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMpvOptions, this, _1), AbstractMenuItem::Icon::None);
	entry.menu().addMenuItem( TRANS("Bindings"), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, std::bind(&PlayerMenus::onMpvBindings, this, _1), AbstractMenuItem::Icon::None);
}

// Step 9: inspector UI. No text-entry action exists in AbstractMenuItem, so
// the command palette falls back to category submenus (plan step 9 fallback);
// each command is one REFRESH_MENU action. Property/option editors read the
// live value first (getPropertyNode / getProperty<T>) and use the existing
// REFRESH_MENU / STORE_AND_OPEN_SLIDER patterns.
namespace
{
// Build a NODE_ARRAY command node: [name, arg...]. Caller owns the node and
// must call mpv_free_node_contents() after commandNode().
mpv_node makeCommandNode(std::string const& name, std::vector<mpv_node> const& args)
{
	mpv_node node{};
	node.format = MPV_FORMAT_NODE_ARRAY;
	node.u.list = new mpv_node_list{};
	node.u.list->num = static_cast<int>(args.size()) + 1;
	node.u.list->values = new mpv_node[node.u.list->num];
	node.u.list->values[0].format = MPV_FORMAT_STRING;
	node.u.list->values[0].u.string = new char[name.size() + 1];
	std::strcpy(node.u.list->values[0].u.string, name.c_str());
	for (std::size_t i = 0; i < args.size(); ++i)
		node.u.list->values[i + 1] = args[i];
	return node;
}

// Execute a zero-arg command via commandNode(). Non-zero-arg commands are
// not executed here (no arg editor in this slice).
void executeZeroArgCommand(MpvWrapper* engine, std::string const& name)
{
	if (!engine)
		return;
	mpv_node args = makeCommandNode(name, {});
	mpv_node result{};
	int rc = engine->commandNode(&args, &result);
	if (rc >= 0)
		mpv_free_node_contents(&result);
	mpv_free_node_contents(&args);
}

// Distinct categories of names, in first-seen order.
std::vector<std::string> mpvCategories(std::vector<std::string> const& names)
{
	std::vector<std::string> cats;
	for (auto const& name : names)
	{
		std::string cat = MpvSchema::categoryOf(name);
		if (std::find(cats.begin(), cats.end(), cat) == cats.end())
			cats.push_back(cat);
	}
	return cats;
}

// Read a live value as a node. Returns false when the query fails.
bool mpvReadNode(MpvWrapper* engine, std::string const& name, mpv_node& node)
{
	if (!engine)
		return false;
	return engine->getPropertyNode(name.c_str(), &node) >= 0;
}

// Editor for a property (isOption=false) or option (isOption=true).
// Reads the live value via getPropertyNode() first; the node format
// selects the widget: FLAG -> REFRESH_MENU toggle, INT64/DOUBLE ->
// STORE_AND_OPEN_SLIDER, STRING -> child menu of the current value.
void mpvAddEditorItem(MenuComponentValue const& entry, MpvWrapper* engine,
		std::string const& name, bool isOption)
{
	if (!engine)
		return;
	// Step 10: observe this displayed property once (deduplicated in
	// MpvWrapper) so MPV_EVENT_PROPERTY_CHANGE updates the cache and
	// refreshes the open menu. The format is resolved from the live
	// node below; observing with MPV_FORMAT_NODE would deliver a node
	// payload, so observe only after the format is known.
	mpv_node node{};
	if (!mpvReadNode(engine, name, node))
	{
		entry.menu().addMenuItem(juce::String(name + " (unavailable)"),
			AbstractMenuItem::REFRESH_MENU,
			[](MenuComponentValue const&) {}, AbstractMenuItem::Icon::None);
		return;
	}
	switch (node.format)
	{
	case MPV_FORMAT_FLAG:
	{
		engine->observeDisplayedProperty(name, MPV_FORMAT_FLAG, true);
		bool current = node.u.flag != 0;
		entry.menu().addMenuItem(juce::String(name),
			AbstractMenuItem::REFRESH_MENU,
			[engine, name, isOption, current](MenuComponentValue const&) {
				// Typed writes via mpv_set_property() / mpv_set_option()
				// (explicit instantiations in MpvWrapper.cpp).
				if (isOption)
					engine->setOption<int>(name.c_str(), current ? 0 : 1);
				else
					engine->setProperty<int>(name.c_str(), current ? 0 : 1);
			},
			current ? AbstractMenuItem::Icon::ToggleOn : AbstractMenuItem::Icon::ToggleOff);
		break;
	}
	case MPV_FORMAT_INT64:
	{
		engine->observeDisplayedProperty(name, MPV_FORMAT_INT64, true);
		double current = static_cast<double>(node.u.int64);
		entry.menu().addMenuItem(juce::String(name),
			AbstractMenuItem::STORE_AND_OPEN_SLIDER,
			[engine, name, isOption](MenuComponentValue const& e) {
				if (double const* v = e.value<double>())
				{
					// Typed writes via mpv_set_property() / mpv_set_option().
					if (isOption)
						engine->setOption<int64_t>(name.c_str(), static_cast<int64_t>(*v));
					else
						engine->setProperty<int64_t>(name.c_str(), static_cast<int64_t>(*v));
				}
			},
			AbstractMenuItem::Icon::None,
			SettingSlider::Params{"%.f", current, current, -1000000., 1000000., 1.});
		break;
	}
	case MPV_FORMAT_DOUBLE:
	{
		engine->observeDisplayedProperty(name, MPV_FORMAT_DOUBLE, true);
		double current = node.u.double_;
		entry.menu().addMenuItem(juce::String(name),
			AbstractMenuItem::STORE_AND_OPEN_SLIDER,
			[engine, name, isOption](MenuComponentValue const& e) {
				if (double const* v = e.value<double>())
				{
					// Typed writes via mpv_set_property() / mpv_set_option().
					if (isOption)
						engine->setOption<double>(name.c_str(), *v);
					else
						engine->setProperty<double>(name.c_str(), *v);
				}
			},
			AbstractMenuItem::Icon::None,
			SettingSlider::Params{"%.2f", current, current, -1000000., 1000000., .01});
		break;
	}
	case MPV_FORMAT_STRING:
	{
		engine->observeDisplayedProperty(name, MPV_FORMAT_STRING, true);
		std::string current = node.u.string ? node.u.string : "";
		entry.menu().addMenuItem(juce::String(name + " = " + current),
			AbstractMenuItem::REFRESH_MENU,
			[engine, name, isOption, current](MenuComponentValue const&) {
				if (isOption)
					engine->setOption(name.c_str(), current.c_str());
				else
					engine->setProperty(name.c_str(), current.c_str());
			},
			AbstractMenuItem::Icon::None);
		break;
	}
	default:
		// NODE_ARRAY / NODE_MAP / BYTE_ARRAY / NONE: read-only display.
		entry.menu().addMenuItem(juce::String(name),
			AbstractMenuItem::REFRESH_MENU,
			[](MenuComponentValue const&) {}, AbstractMenuItem::Icon::None);
		break;
	}
	mpv_free_node_contents(&node);
}
} // namespace

void PlayerMenus::onMpvCommands(MenuComponentValue const& entry)
{
	// Fallback (no text entry in AbstractMenuItem): category submenus.
	// Each command is one REFRESH_MENU action; onMpvCommand executes
	// zero-arg commands via commandNode().
	std::vector<std::string> cats;
	for (auto const& cmd : m_mpvSchema.commands())
	{
		std::string cat = MpvSchema::categoryOf(cmd.name);
		if (std::find(cats.begin(), cats.end(), cat) == cats.end())
			cats.push_back(cat);
	}
	for (auto const& cat : cats)
	{
		entry.menu().addMenuItem(juce::String(cat),
			AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[this, cat](MenuComponentValue const& e) {
				for (auto const& cmd : m_mpvSchema.commands())
				{
					if (MpvSchema::categoryOf(cmd.name) != cat)
						continue;
					e.menu().addMenuItem(juce::String(cmd.name),
						AbstractMenuItem::REFRESH_MENU,
						std::bind(&PlayerMenus::onMpvCommand, this, _1, cmd.name),
						AbstractMenuItem::Icon::None);
				}
			},
			AbstractMenuItem::Icon::None);
	}
}

void PlayerMenus::onMpvCommand(MenuComponentValue const&, std::string const& name)
{
	// Zero-arg commands execute via commandNode() (mpv_command_node);
	// commands with args are not executed in this slice (no arg editor
	// yet). Never mpv_command_string for structured args.
	for (auto const& cmd : m_mpvSchema.commands())
	{
		if (cmd.name == name)
		{
			if (cmd.args.empty())
				executeZeroArgCommand(videoEngine, name);
			break;
		}
	}
}

void PlayerMenus::onMpvProperties(MenuComponentValue const& entry)
{
	for (auto const& cat : mpvCategories(m_mpvSchema.properties()))
	{
		entry.menu().addMenuItem(juce::String(cat),
			AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[this, cat](MenuComponentValue const& e) {
				for (auto const& name : m_mpvSchema.properties())
				{
					if (MpvSchema::categoryOf(name) != cat)
						continue;
					e.menu().addMenuItem(juce::String(name),
						AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
						std::bind(&PlayerMenus::onMpvProperty, this, _1, name),
						AbstractMenuItem::Icon::None);
				}
			},
			AbstractMenuItem::Icon::None);
	}
}

void PlayerMenus::onMpvProperty(MenuComponentValue const& entry, std::string const& name)
{
	// Editor menu: reads the live value first, then adds the widget
	// matching its node format (flag / int64 / double / string).
	// mpvAddEditorItem() observes the property once (deduplicated in
	// MpvWrapper) so external changes refresh this menu.
	mpvAddEditorItem(entry, videoEngine, name, false);
}

void PlayerMenus::onMpvOptions(MenuComponentValue const& entry)
{
	for (auto const& cat : mpvCategories(m_mpvSchema.options()))
	{
		entry.menu().addMenuItem(juce::String(cat),
			AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[this, cat](MenuComponentValue const& e) {
				for (auto const& name : m_mpvSchema.options())
				{
					if (MpvSchema::categoryOf(name) != cat)
						continue;
					e.menu().addMenuItem(juce::String(name),
						AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
						[this, name](MenuComponentValue const& e2) {
							mpvAddEditorItem(e2, videoEngine, name, true);
						},
						AbstractMenuItem::Icon::None);
				}
			},
			AbstractMenuItem::Icon::None);
	}
}

void PlayerMenus::onMpvBindings(MenuComponentValue const& entry)
{
	// Read-only: key -> cmd (plus comment when present).
	for (auto const& binding : m_mpvSchema.bindings())
	{
		juce::String label = juce::String(binding.key + " -> " + binding.cmd);
		if (!binding.comment.empty())
			label += juce::String(" (" + binding.comment + ")");
		entry.menu().addMenuItem(label, AbstractMenuItem::REFRESH_MENU,
			[](MenuComponentValue const&) {}, AbstractMenuItem::Icon::None);
	}
}
void PlayerMenus::initFromMediaDependantSettings()
{
	videoEngine->setCrop(m_settings.getValue(SETTINGS_CROP, "").toUTF8().getAddress());

	videoEngine->setAudioOutputDevice(m_settings.getValue(SETTINGS_AUDIO_OUTPUT).toUTF8().getAddress(), m_settings.getValue(SETTINGS_AUDIO_DEVICE).toUTF8().getAddress());
}
void PlayerMenus::initBoolSetting(const char* name)
{
	videoEngine->setConfigOptionBool(name, m_settings.getBoolValue(name, videoEngine->getConfigOptionBool(name)));
}
void PlayerMenus::initIntSetting(const char* name)
{
	initIntSetting(name, videoEngine->getConfigOptionInt(name));
}
void PlayerMenus::initIntSetting(const char* name, int defaultVal)
{
	videoEngine->setConfigOptionInt(name, m_settings.getIntValue(name, defaultVal));
}
void PlayerMenus::initStrSetting(const char* name)
{
	videoEngine->setConfigOptionString(name, m_settings.getValue(name, videoEngine->getConfigOptionString(name).c_str()).toUTF8().getAddress());
}

void PlayerMenus::initFromSettings()
{
	m_viewHandler.setFullScreen(m_settings.getBoolValue(SETTINGS_FULLSCREEN, true));
	juce::File shortcuts(juce::File::getCurrentWorkingDirectory().getChildFile(SHORTCUTS_FILE));
	Languages::getInstance().setCurrentLanguage(m_settings.getValue(SETTINGS_LANG, "").toUTF8().getAddress());
	AppProportionnalComponent::setItemHeightPercentageRelativeToScreen(m_settings.getIntValue(SETTINGS_FONT_SIZE, 100));
	if(shortcuts.exists())
	{
		shortcuts.readLines(m_shortcuts);
	}
	m_autoSubtitlesHeight=m_settings.getBoolValue(SETTINGS_AUTO_SUBTITLES_HEIGHT, m_autoSubtitlesHeight);

	initBoolSetting(CONFIG_BOOL_OPTION_HARDWARE);

	initIntSetting(CONFIG_INT_OPTION_SUBTITLE_SIZE);
	initIntSetting(CONFIG_INT_OPTION_SUBTITLE_OUTLINE_THICKNESS);
	initIntSetting(CONFIG_INT_OPTION_SUBTITLE_MARGIN);
	initIntSetting(CONFIG_INT_OPTION_SUBTITLE_OPACITY);

	//initIntSetting(CONFIG_INT_OPTION_SUBTITLE_OUTLINE_OPACITY);
	//initIntSetting(CONFIG_INT_OPTION_SUBTITLE_SHADOW_OPACITY);
	initIntSetting(CONFIG_INT_OPTION_SUBTITLE_BACKGROUND_OPACITY);

	initIntSetting(CONFIG_COLOR_OPTION_SUBTITLE_COLOR);
	initIntSetting(CONFIG_COLOR_OPTION_SUBTITLE_BACKGROUND_COLOR);
	initIntSetting(CONFIG_COLOR_OPTION_SUBTITLE_OUTLINE_COLOR);
	initIntSetting(CONFIG_COLOR_OPTION_SUBTITLE_SHADOW_COLOR);

	initIntSetting(CONFIG_INT_OPTION_VIDEO_QUALITY);
	initIntSetting(CONFIG_INT_OPTION_VIDEO_DEINTERLACE);
	initStrSetting(CONFIG_STRING_OPTION_VIDEO_DEINTERLACE_MODE);

	std::string audioFilters;
	juce::String preset = m_settings.getValue(CONFIG_STRING_OPTION_AUDIO_EQUALIZER_PRESET, juce::String(videoEngine->getConfigOptionString(CONFIG_STRING_OPTION_AUDIO_EQUALIZER_PRESET).c_str()));
	if(!preset.isEmpty())
	{
		if(!audioFilters.empty())
		{
			audioFilters += ":";
		}
	#ifdef AOUT_FILTER_EQUALIZER
		audioFilters += AOUT_FILTER_EQUALIZER;
	#endif
		videoEngine->setConfigOptionString(CONFIG_STRING_OPTION_AUDIO_EQUALIZER_PRESET, preset.toUTF8().getAddress());
	}

	if(!audioFilters.empty())
	{
	#ifdef AOUT_FILTER_EQUALIZER
		videoEngine->setConfigOptionString("audio-filter", AOUT_FILTER_EQUALIZER);
	#endif
	}

}

namespace MediatimesFileConstants
{
    constexpr static const char* const fileTag        = "PROPERTIES";
    constexpr static const char* const valueTag       = "VALUE";
    constexpr static const char* const nameAttribute  = "name";
    constexpr static const char* const valueAttribute = "val";
}
void PlayerMenus::updateMediaTimeCache()
{
	m_mediaTimesIndexCache.clear();
	for (std::size_t i = 0;i!=m_mediaTimes.size();++i)
	{
		m_mediaTimesIndexCache.emplace(std::next(m_mediaTimes.begin(), i)->first, i);
	}
}
void PlayerMenus::saveMediaTime(std::string const& media, int time)
{
	if((!m_mediaTimes.empty()) && m_mediaTimes.front().first == media)
	{
		// most current case
		m_mediaTimes.front().second = time;
		updateMediaTimeCache();
	}
	else
	{
		auto it = std::find_if(m_mediaTimes.begin(), m_mediaTimes.end(), [&media](auto const& entry)
		{
			return entry.first == media;
		});
		if(it == m_mediaTimes.end())
		{
			// new media, pretty current as well
			m_mediaTimes.emplace_front(media, time);
			if(m_mediaTimes.size()>MAX_MEDIA_TIME_IN_SETTINGS)
			{
				m_mediaTimes.erase(std::next(m_mediaTimes.begin(), MAX_MEDIA_TIME_IN_SETTINGS));
			}
		}
		else
		{
			// less often, we open an old media
			it->second = time;
			//move it first
			m_mediaTimes.splice(m_mediaTimes.begin(), m_mediaTimes, it);
		}
		updateMediaTimeCache();
	}

}
void PlayerMenus::loadMediaTimesFromFile()
{
    if (auto doc = parseXMLIfTagMatches(juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory().getChildFile(MEDIA_TIMES_FILE),
		MediatimesFileConstants::fileTag))
    {
        for (auto* e : doc->getChildWithTagNameIterator (MediatimesFileConstants::valueTag))
        {
            auto const& media = e->getStringAttribute (MediatimesFileConstants::nameAttribute);
			auto time = e->getIntAttribute (MediatimesFileConstants::valueAttribute);
			m_mediaTimes.emplace_back(media.toUTF8().getAddress(), time);
			if(m_mediaTimes.size()>=MAX_MEDIA_TIME_IN_SETTINGS)
			{
				break;
			}
        }
    }
	updateMediaTimeCache();
}
void PlayerMenus::saveMediaTimesToFile()
{
    XmlElement doc (MediatimesFileConstants::fileTag);
    for (std::pair<std::string, int> const& entry : m_mediaTimes)
    {
        auto* e = doc.createNewChildElement (MediatimesFileConstants::valueTag);
        e->setAttribute (MediatimesFileConstants::nameAttribute, entry.first);
		e->setAttribute (MediatimesFileConstants::valueAttribute, entry.second);
    }
    doc.writeTo (juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory().getChildFile(MEDIA_TIMES_FILE), {});
}

void PlayerMenus::saveCurrentMediaTime(bool toFileSystem)
{
	if(!videoEngine || !videoEngine->isPlaying())
	{
		return;
	}
	juce::String media = juce::URL::removeEscapeChars(videoEngine->getCurrentPlayListItem().c_str());
	if(!media.isEmpty())
	{
		int const time = std::floor( videoEngine->GetTime() / 1000.);
		int const end = std::floor( videoEngine->GetLength() / 1000.);
		if(end > 0)
		{
			saveMediaTime(media.toUTF8().getAddress(), ((time/(double)end)>MEDIA_END_DETECTION_RADIO) ? -1 : time);
		}
		if(toFileSystem)
		{
			saveMediaTimesToFile();
		}
	}
}

int PlayerMenus::getMediaEntryTime(std::string const& name) const
{
	auto it = m_mediaTimesIndexCache.find(name);
	return(it != m_mediaTimesIndexCache.end() && it->second < m_mediaTimes.size()) ?
		std::next(m_mediaTimes.begin(),it->second)->second :
		0;
}
int PlayerMenus::getMediaSavedTime(std::string const& name) const
{
	return std::max(getMediaEntryTime(name), 0);
}
bool PlayerMenus::isMediaDone(std::string const& name) const
{
	return getMediaEntryTime(name) < 0;
}

void PlayerMenus::listShortcuts(MenuComponentValue const& entry, FileMethod const& fileMethod, juce::StringArray const& shortcuts)
{
	for(int i=0;i<shortcuts.size();++i)
	{
		juce::File path(shortcuts[i]);
		juce::String driveRoot = path.getFullPathName().upToFirstOccurrenceOf(juce::File::getSeparatorString(), false, false);
		juce::String drive = path.getVolumeLabel().isEmpty() ? driveRoot : (path.getVolumeLabel()+"("+driveRoot + ")" );
		entry.menu().addMenuItem(path.getFileName() + "-" + drive, AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[fileMethod, path](MenuComponentValue const& v){return fileMethod(v, path);}, AbstractMenuItem::Icon::FolderShortcut);
	}
}


void PlayerMenus::listRootFiles(MenuComponentValue const& entry, FileMethod const& fileMethod)
{
	juce::Array<juce::File> destArray;
	juce::File::findFileSystemRoots(destArray);

	for(int i=0;i<destArray.size();++i)
	{
		juce::File const& file(destArray[i]);
		entry.menu().addMenuItem( name(file), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[file, fileMethod](MenuComponentValue const& v){return fileMethod(v, file);}, getIcon(file));
	}

}

void PlayerMenus::listRecentPath(MenuComponentValue const& entry, FileMethod const&  fileMethod, juce::File const& path)
{
	if(path.exists())
	{
		juce::File f(path);
		//try to re-build file folder hierarchy
		if(!f.isDirectory())
		{
			f = f.getParentDirectory();
		}
		juce::Array<juce::File> parentFolders;
		juce::File p = f.getParentDirectory();
		while(p.getFullPathName() != f.getFullPathName())
		{
			parentFolders.add(f);
			f = p;
			p = f.getParentDirectory();
		}
		parentFolders.add(f);

		//re-create shortcuts as if the user browsed to the last used folder
		for(int i=parentFolders.size()-1;i>=0;--i)
		{
			juce::File const& file(parentFolders[i]);
			entry.menu().addRecentMenuItem( name(file), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
				[file, fileMethod](MenuComponentValue const& v){return fileMethod(v, file);}, AbstractMenuItem::Icon::Back);
		}
		//select the last item
		entry.menu().forceMenuRefresh();
	}
}


void PlayerMenus::mayOpen(AbstractMenu& menu, juce::String const& str)
{
	// JUCEApplication passes the command line as a single quoted string with a
	// trailing space (e.g. '"C:\path\file.mp4" '), so endsWith("\"") fails and
	// the file is never opened. Trim whitespace first, then strip quotes.
	juce::String trimmed = str.trimEnd();
	// JUCE String::substring(startIndex, endIndex) is end-exclusive: the
	// closing quote sits at index length-1, so endIndex must be length-1.
	// The old length-2 dropped the last filename character ('test.mp4' -> 'test.mp').
	juce::File path = (trimmed.startsWith("\"")&&trimmed.endsWith("\""))?trimmed.substring(1, trimmed.length()-1):trimmed;
	std::deque<juce::File> q;
	if(path.isDirectory())
	{
		// path is folder
		q.emplace_back(path);
	}
	// parents
	for(juce::File folder = path.getParentDirectory();
		folder.isDirectory() && (q.empty() || folder!=q.front());
		folder = q.front().getParentDirectory())
	{
		q.emplace_front(folder);
	}
	// unwind
	for(juce::File const& folder:q)
	{
		menu.addRecentMenuItem( name(folder), AbstractMenuItem::STORE_AND_OPEN_CHILDREN,
			[this, folder](MenuComponentValue const& v){return this->onMenuOpenFolder(v, folder);}, AbstractMenuItem::Icon::Back);
	}
	menu.forceMenuRefresh();
	if(path.existsAsFile() && extensionMatch(Extensions::get().videoExtensions(), path))
	{
		//open
		onMenuOpenFile({menu, {}}, path);
	}
}
void PlayerMenus::listFiles(MenuComponentValue const& entry, juce::File const& file,
	FileMethod const& fileMethod, FileMethod const& folderMethod)
{
	if(file.isDirectory())
	{
		bool const byDate = m_settings.getBoolValue(SETTINGS_SORT_BY_DATE, SETTINGS_SORT_BY_DATE_DEFAULT);
		bool const groupByType = m_settings.getBoolValue(SETTINGS_GROUP_BY_TYPE, SETTINGS_GROUP_BY_TYPE_DEFAULT);

		juce::Array<juce::File> destArray;
		file.findChildFiles(destArray, juce::File::findDirectories|juce::File::ignoreHiddenFiles, false);
		FileSorter sorter(Extensions::get().supportedExtensions(), byDate, groupByType);
		destArray.sort(sorter);
		for(int i=0;i<destArray.size();++i)
		{
			juce::File const& f(destArray[i]);
			entry.menu().addMenuItem( name(f), AbstractMenuItem::STORE_AND_OPEN_CHILDREN, [=](MenuComponentValue const& v){folderMethod(v, f);}, AbstractMenuItem::Icon::Folder);

		}
		destArray.clear();
		file.findChildFiles(destArray, juce::File::findFiles|juce::File::ignoreHiddenFiles, false);
		destArray.sort(sorter);
		for(int i=0;i<destArray.size();++i)
		{
			juce::File const& f(destArray[i]);
			juce::URL url(f);
			auto icon = getIcon(f);
			if(icon == AbstractMenuItem::Icon::Display && isMediaDone(url.toString(false).fromLastOccurrenceOf ("/", false, true).toUTF8().getAddress()))
			{
				icon = AbstractMenuItem::Icon::DisplayChecked;
			}
			entry.menu().addMenuItem( name(f), AbstractMenuItem::EXECUTE_ONLY, [=](MenuComponentValue const& v){return fileMethod(v, f);}, icon);

		}
	}
}