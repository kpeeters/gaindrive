#pragma once

#include "clients.hh"
#include "coverstore.hh"
#include "isearch.hh"
#include "localpane.hh"
#include "loginview.hh"
#include "otherusers.hh"
#include "panes.hh"
#include "panestrip.hh"
#include "playback.hh"
#include "playerbar.hh"
#include "serverconfig.hh"
#include "settings.hh"
#include "settingspage.hh"
#include "trackinfo.hh"
#include "uploads.hh"
#include "videoview.hh"
#include "workpool.hh"

#include <memory>

#include <gtkmm/applicationwindow.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/overlay.h>
#include <gtkmm/paned.h>
#include <gtkmm/revealer.h>
#include <gtkmm/stack.h>
#include <gtkmm/togglebutton.h>

#include <memory>
#include <vector>

class ApiClient;
struct ApiResult;
struct Session;

class Mpris;
namespace Gtk { class CssProvider; }

class MainWindow : public Gtk::ApplicationWindow {
	public:
		MainWindow();
		~MainWindow() override;

	private:
		void restore_size();
		void save_size();
		void show_login(const std::string& error);
		void login(const std::string& url, const std::string& user, const std::string& password);
		void logged_in(const ApiResult& r, const Session& s);
		// The browse view, with the lists of the scope's server.
		void open_browse();
		// Back to the login view, forgetting nothing on disk.
		void end_session(const std::string& error);
		// The login view over the browse view, which Cancel goes back to.
		void add_server();
		void relogin(const std::string& key);
		void remove_server(const std::string& key);
		void rename_server(const std::string& key, const std::string& name);
		// One server logs out; the others carry on.
		void drop_client(const std::string& key, const std::string& message);
		// The server list or its states changed.
		void servers_changed();
		std::shared_ptr<ApiClient> client_for(const std::string& key) const;
		// The servers the sections list: the one picked, or all.
		std::vector<std::shared_ptr<ApiClient>> scope() const;
		void set_scope(const std::string& key);
		// The lists again, for another scope or server set.
		void reload_lists();
		// Every server, not just the scope's: the others listen regardless.
		void poll_other_users();
		// The host, or user@host when another server shares it.
		std::string server_label(const std::string& key) const;
		// Those with a session, by key and label, in servers.json's order.
		std::vector<std::pair<std::string, std::string>> server_choices() const;
		void failed(const ApiResult& r);
		void notify(const std::string& text);

		// The sidebar's sections, by their stack names.
		void show_section(const std::string& name);
		// The same by selecting its row, as a click would. The Library's
		// sources ("library", "uploads", "local") share one row.
		void select_section(const std::string& name);
		std::vector<SourceSwitch*> source_switches();
		// The first gaindrive server taking this account's uploads, asked
		// again whenever the servers change; the uploads section shows only
		// while there is one.
		void find_upload_server();
		void set_upload_server(std::shared_ptr<ApiClient> api, bool admin);
		void delete_upload(const Album& a);
		void promote_upload(const Album& a, const std::string& artist);
		void promoted(const ApiResult& r);
		// Reloads the section's artists and opens `album` under `artist`.
		void reveal_album(const ItemRef& artist, const ItemRef& album);
		void open_artist(const Artist& a);
		// `mark_id` points at a track without playing it: what another
		// user is listening to.
		void open_album(const ItemRef& album, const std::string& play_id,
		                const std::string& mark_id="");
		void album_loaded(const Album& a);
		void play(const std::vector<Song>& songs, size_t index);
		void star(ListRow::Kind kind, const ItemRef& ref, bool on);
		// setWatched on the songs' server, then every pane follows.
		void set_watched(const std::vector<ItemRef>& songs, bool on);
		void close_video();
		void install_tune_closers();
		void close_cards();
		void build_tabs();
		void set_narrow(bool narrow);
		// One pane back in a narrow strip.
		void back();
		// The last view, kept in view.json and reopened at login.
		void save_view();
		void restore_view();
		// Shows pane `depth` and puts the back links right.
		void go(int depth);
		void update_back();
		void fullscreen_changed();
		void apply_theme();
		void apply_text_scale();
		std::vector<Pane*> all_panes();
		// The pane holding the keyboard focus, else the strip's active one.
		Pane *active_pane();

		// First, so that it is destroyed last: its threads are joined while
		// everything they might still touch is alive.
		WorkPool                   pool_;
		AppSettings                settings_;
		Clients                    clients_;
		CoverStore                 covers_;
		std::vector<ServerConfig>  servers_;
		Playback                   playback_;

		Gtk::Stack                 stack_;
		LoginView                  login_;

		// Says when the window is narrow enough for the phone-like layout.
		NarrowBox                  browse_;
		Gtk::Revealer              notice_;
		Gtk::Label                 notice_text_;
		sigc::connection           notice_timer_;
		// main_ with the volume and equaliser card floating over it.
		Gtk::Overlay               body_;
		Gtk::Paned                 main_;
		Gtk::Box                   sidebar_;
		Gtk::ListBox               nav_;
		Gtk::ScrolledWindow        queue_scroll_;
		QueueView                  queue_;
		OtherUsers                 users_;

		// content_ over the incremental search's minibuffer, which takes
		// its own height so it cannot cover the last row, the one a search
		// is most likely to have landed on.
		Gtk::Box                   content_box_{Gtk::Orientation::VERTICAL};
		ISearch                    isearch_;
		// The panes, or a film in their place.
		Gtk::Stack                 content_;
		VideoView                  video_;
		Gtk::Stack                 left_, middle_;
		ArtistPane                 artists_;
		UploadsPane                uploads_;
		LocalPane                  local_;
		PlaylistsPane              playlists_;
		RecentsPane                recents_;
		SearchPane                 search_;
		SettingsPane               settings_pane_;
		AlbumPane                  albums_;
		PlaylistPane               playlist_;
		SettingsPage               settings_page_;
		TrackPane                  tracks_;
		// Three columns, as on the web client: a section, what was picked in
		// it, and an album's tracks; fewer in a smaller window. After the
		// panes, so it goes first and unparents them while they still exist.
		PaneStrip                  strip_;
		PlayerBar                  bar_;
		// Floats over the panes beside the equaliser's card; one at a time.
		TrackInfo                  info_card_;
		// The sections, below the bar, in place of the sidebar when narrow.
		Gtk::Box                   tabs_;
		std::vector<Gtk::ToggleButton*> tab_buttons_;
		bool                       narrow_=false;
		// What the track pane's back link names: the album's artist.
		std::string                tracks_back_;
		// What is open, as reopened at the next start: each item by id and
		// name, since a rescan can hand an id to something else.
		struct View {
			std::string section="library";
			ItemRef     artist;
			std::string artist_name;
			ItemRef     playlist;
			std::string playlist_name;
			std::string settings;
			ItemRef     album;
			std::string album_title;
		};
		View                       view_;
		// Set while an album reopens by id alone: the title it must have.
		std::string                expect_album_;
		// While restore_view() runs, before its restores are queued.
		bool                       restoring_view_=false;
		bool                       upload_admin_=false;
		unsigned                   upload_probe_=0;
		std::unique_ptr<PromoteDialog> promote_;
		// GTK's own dark preference at startup, which "auto" goes back to.
		bool                       gtk_dark_=false;
		// gtk-xft-dpi as the desktop set it, text scaling included.
		int                        desktop_dpi_=0;
		// The sidebar's width as last dragged, kept while it is hidden.
		int                        sidebar_width_=0;
		// The web's dark-theme accent, on the display while the theme is dark.
		Glib::RefPtr<Gtk::CssProvider> dark_css_;
		bool                       dark_css_on_=false;
		// Last, so it goes first, before what it reports on.
		std::unique_ptr<Mpris>     mpris_;
};
