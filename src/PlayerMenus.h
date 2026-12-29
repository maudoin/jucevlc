
#ifndef PLAYER_MENUS_H
#define PLAYER_MENUS_H

#include <JuceHeader.h>
#include "MpvWrapper.h"
#include "MpvSchema.h"
#include "AbstractMenu.h"
#include <sstream>
#include <set>


namespace
{
class BackgoundUPNP;
}


class PlayerMenus
{
public:
	struct ViewHandler
	{
		virtual ~ViewHandler() = default;
		virtual void handleFullRelayout() = 0;
		virtual void handleControlRelayout() = 0;
		virtual void closeFileMenu() = 0;
		virtual void playPlayListItem(int index, std::string const& name) = 0;
		virtual bool isFullScreen()const = 0;
		virtual void setFullScreen(bool fs = true) = 0;
	};
private:
	//all thos pointers are fine, they are owned by the instance that owns this
	MpvWrapper* videoEngine;
	ViewHandler& m_viewHandler;

	std::unique_ptr<BackgoundUPNP> mediaUPNPList;

	juce::PropertiesFile m_settings;
	MpvSchema m_mpvSchema;
	std::list<std::pair<std::string, int>> m_mediaTimes;
	std::map<std::string, std::size_t> m_mediaTimesIndexCache;
	juce::StringArray m_shortcuts;
	bool m_autoSubtitlesHeight;

public:
    PlayerMenus(std::unique_ptr<MpvWrapper> const& videoEngine, ViewHandler* viewHandler);
    virtual ~PlayerMenus();

	void mayOpen(AbstractMenu& menu, juce::String const& pathStr);

	MpvWrapper& player();

	bool isAutoSubtitlesHeight()const;

	int getMediaSavedTime(std::string const& name) const;
	bool isMediaDone(std::string const& name) const;
	void saveFullscreenState(bool);
	void saveCurrentMediaTime(bool toFileSystem = false);
	void initFromSettings();
	void initFromMediaDependantSettings();

	void appendAndPlay(std::string const&path);

	using FileMethod = AbstractMenu::FileMethod;

	/////////////// MenuTree
	void onFileMenuRoot(MenuComponentValue const&, FileMethod const& fileMethod);
	void onOptionMenuRoot(MenuComponentValue const&);
	void onFileMenuSettings(MenuComponentValue const&);

	void onMenuLoadSubtitle(MenuComponentValue const&, FileMethod const& fileMethod);
	void onMenuListRootFiles(MenuComponentValue const&, FileMethod const& fileMethod);
	void onMenuListUPNPFiles(MenuComponentValue const&, std::vector<std::string> const& path);
	void onMenuListFavorites(MenuComponentValue const&, FileMethod const& fileMethod);

	void onMenuAddFavorite (MenuComponentValue const&, juce::String const& path);
	void onMenuRemoveFavorite (MenuComponentValue const&, juce::String const& path);
	void mayPurgeFavorites();
	void writeFavorites();
	void onMenuSortFilter (MenuComponentValue const&);
    void onMenuOpenFile (MenuComponentValue const&, juce::File const& file);
    void onMenuOpenFolder (MenuComponentValue const&, juce::File const& file);
    void onMenuOpenUnconditionnal (MenuComponentValue const&,  juce::String const& path);
    void onMenuQueue (MenuComponentValue const&,  juce::String const& path);
    void onMenuOpenSubtitleFolder (MenuComponentValue const&, juce::File const& file);
    void onMenuOpenSubtitleFile (MenuComponentValue const&, juce::File const& file);
    void onMenuOpenPlaylist (MenuComponentValue const&, juce::File const& file);

	void onVLCOptionIntSelect(MenuComponentValue const&, std::string const&, int i);
    void onVLCOptionIntListMenu (MenuComponentValue const&, std::string const&);
    void onVLCOptionIntRangeMenu (MenuComponentValue const&, const char* );
	void onVLCOptionStringSelect(MenuComponentValue const&, std::string const&, std::string const& i);
    void onVLCOptionStringMenu (MenuComponentValue const&, std::string const&);
	void onVLCAudioChannelSelect(MenuComponentValue const&);
	void onVLCAudioOutputDeviceSelect(MenuComponentValue const&, std::string const& output, std::string const& device);
    void onVLCAudioOutputSelect(MenuComponentValue const&, std::string const&, std::vector< std::pair<std::string, std::string> >const&);
    void onVLCAudioOutputList(MenuComponentValue const&);
	void onMenuSearchOpenSubtitlesSelectName(MenuComponentValue const&, juce::String const& name);
	void onMenuSearchOpenSubtitlesSelectLanguage(MenuComponentValue const&, juce::String const& name);
	void onMenuListOpenSubtitles(MenuComponentValue const&, juce::String const& url);
	void onMenuDowloadOpenSubtitle(MenuComponentValue const&, juce::String const& url);
	void onMenuSubtitlePositionAutomaticMode(MenuComponentValue const&);
	void onMenuSubtitlePositionCustomMode(MenuComponentValue const&);
	void onMenuSubtitlePositionMode(MenuComponentValue const&);
	void onMenuSubtitleSelect(MenuComponentValue const&, int i);
    void onMenuSubtitlePosition (MenuComponentValue const&);
	void onVLCOptionColor(MenuComponentValue const&, std::string);
    void onMenuSubtitleSelectMenu (MenuComponentValue const&);
    void onMenuSubtitleFontMenu (MenuComponentValue const&);
    void onMenuSubtitleMenu (MenuComponentValue const&);
	void onMenuZoomSlider (MenuComponentValue const& value);
    void onMenuCrop (MenuComponentValue const&, juce::String const& crop);
    void onMenuAutoCrop (MenuComponentValue const&);
    void onMenuCropList (MenuComponentValue const&);
    void onMenuRate (MenuComponentValue const&, double rate);
    void onMenuCustomRate (MenuComponentValue const&);
    void onMenuRateListAndSlider (MenuComponentValue const&);
    void onMenuSetAspectRatio(MenuComponentValue const&, juce::String const& ratio);
    void onMenuShiftAudio(double s);
    void onMenuShiftAudioSlider(MenuComponentValue const&);
    void onMenuShiftSubtitles(double s);
    void onMenuShiftSubtitlesSlider(MenuComponentValue const&);
	void onVLCAoutStringSelect(MenuComponentValue const&, std::string const&, std::string const&, std::string const&i);
    void onVLCAoutStringSelectListMenu (MenuComponentValue const&, std::string const&, std::string const&);

    void onMenuAudioTrack (MenuComponentValue const&, int id);
    void onMenuAudioTrackList (MenuComponentValue const&);
    void onMenuVideoTrack (MenuComponentValue const&, int id);
    void onMenuVideoTrackList (MenuComponentValue const&);
	void onMenuVideoContrast (MenuComponentValue const&);
	void onMenuVideoBrightness (MenuComponentValue const&);
	void onMenuVideoHue (MenuComponentValue const&);
	void onMenuVideoSaturation (MenuComponentValue const&);
	void onMenuVideoGamma (MenuComponentValue const&);
	void onMenuVideoAdjust (MenuComponentValue const&);

    void onMenuFullscreen(MenuComponentValue const&, bool fs);

	void onMenuExit(MenuComponentValue const&);
	void onMenuExitConfirmation(MenuComponentValue const&);
	void onMenuSoundOptions(MenuComponentValue const&);
	void onMenuRatio(MenuComponentValue const&);
	void onMenuVideoAdjustOptions(MenuComponentValue const&);
	void onMenuVideoOptions(MenuComponentValue const&);
	void onPlaylistItem(MenuComponentValue const&, int index);
	void onShowPlaylist(MenuComponentValue const&);
	void onLanguageOptions(MenuComponentValue const&);
	void onLanguageSelect(MenuComponentValue const&, std::string const& lang);
	void onSetPlayerFonSize(MenuComponentValue const&, int size);
	void onPlayerFonSize(MenuComponentValue const&);
	void onSetVLCOptionInt(MenuComponentValue const&, std::string const& name, int enable);
	void onSetVLCOption(MenuComponentValue const&, std::string const& name, bool enable);
	void onPlayerOptions(MenuComponentValue const&);

	// MPV inspector (plan steps 8-10). onMpvMenuRoot refreshes the schema
	// on open and exposes the four submenus; editors observe displayed
	// properties once (deduplicated in MpvWrapper) and write via
	// mpv_command_node() / mpv_set_property() / mpv_set_option().
	void onMpvMenuRoot(MenuComponentValue const&);
	void onMpvCommands(MenuComponentValue const&);
	void onMpvCommand(MenuComponentValue const&, std::string const& name);
	void onMpvProperties(MenuComponentValue const&);
	void onMpvProperty(MenuComponentValue const&, std::string const& name);
	void onMpvOptions(MenuComponentValue const&);
	void onMpvBindings(MenuComponentValue const&);


private:

	static AbstractMenuItem::Icon getIcon(juce::String const& e);
	static AbstractMenuItem::Icon getIcon(juce::File const& f);

	void saveMediaTime(std::string const& media, int time);
	void loadMediaTimesFromFile();
	void saveMediaTimesToFile();
	void updateMediaTimeCache();
	int getMediaEntryTime(std::string const& media) const;

	static void listRecentPath(MenuComponentValue const&, FileMethod const& fileMethod, juce::File const& path);
	void listFiles(MenuComponentValue const&,
		juce::File const& file, FileMethod const& fileMethod, FileMethod const& folderMethod);
	static void listShortcuts(MenuComponentValue const&, FileMethod const& fileMethod, juce::StringArray const& shortcuts);
	static void listRootFiles(MenuComponentValue const&, FileMethod const& fileMethod);

	void initBoolSetting(const char* name);
	void initIntSetting(const char* name);
	void initIntSetting(const char* name, int defaultVal);
	void initStrSetting(const char* name);

    bool downloadedSubtitleSeekerResult(MenuComponentValue const&, juce::String const& resultSite,
                                                    char* cstr,
                                                     juce::String const& siteTarget,
                                                     std::string const& match,
                                                     std::string const& downloadURLPattern );

};

#endif //PLAYER_MENUS_H
