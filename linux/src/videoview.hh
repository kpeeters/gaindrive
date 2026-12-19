#pragma once

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/overlay.h>
#include <gtkmm/picture.h>
#include <gtkmm/popover.h>
#include <gtkmm/revealer.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/togglebutton.h>
#include <nlohmann/json_fwd.hpp>
#include <sigc++/connection.h>

#include <memory>
#include <string>
#include <vector>

class ApiClient;
class Playback;
struct AppSettings;
struct ItemRef;
struct Song;

// A film as it plays: the picture, subtitles, chapters, and controls that get
// out of the way. Playback owns what plays, so the player bar keeps working
// alongside.
class VideoView : public Gtk::Overlay {
	public:
		struct Cue {
			double      start=0, end=0;
			std::string text;
		};

		VideoView(Playback& playback, AppSettings& settings);
		~VideoView() override;

		// Fetches this film's captions and chapters; again only for another
		// film.
		void show_film(const Song& film, std::shared_ptr<ApiClient> api);
		void set_fullscreen(bool on);
		// The film's keys. The window feeds them in, because clicking the
		// picture does not give this view the keyboard focus.
		bool key(guint keyval, guint keycode, Gdk::ModifierType state);

		sigc::signal<void()> signal_close;
		// Asks the window to toggle fullscreen.
		sigc::signal<void()> signal_fullscreen;
		// The chapter now playing changed: its 0-based index in this
		// film's list, or -1 for none.
		sigc::signal<void(int)> signal_chapter;
		// A save changed this film's chapters; `list` is saveChapters'
		// array, as getAlbumChapters gives it.
		sigc::signal<void(const ItemRef& film, const nlohmann::json& list)> signal_chapters_saved;

	private:
		struct Chapter {
			double      start=0;
			std::string name;
		};

		void select_caption(int row);
		// getChapters' or saveChapters' "chapters" into chapters_,
		// writable_ and source_.
		void read_chapters(const nlohmann::json& ch);
		// The transport's chapter controls and the panel, after a change
		// in what the film has.
		void fill_chapters();
		// The panel's rows: chapters_ to read, draft_ while editing.
		void fill_panel();
		// fill_panel() once the handler that asked has returned, as that
		// handler's own widget is among the rows replaced. A row index to
		// focus the name of, or -1.
		void queue_fill_panel(int focus_row=-1);
		// Save, Cancel and the message, without rebuilding the rows, which
		// would take the caret out of a name being typed.
		void update_footer();
		bool dirty() const;
		void set_editing(bool on);
		void edit_clicked();
		void add_chapter();
		void save_chapters();
		// Puts draft_[i] at `start`, keeping the draft in order.
		void move_chapter(size_t i, double start);
		// The chapter `seconds` falls in, or -1 before the first.
		int  chapter_at(double seconds) const;
		void chapter_prev();
		void chapter_next();
		void update_chapter();
		bool tick();
		void size_caption();
		// Shows the controls and starts the clock that hides them again.
		void poke();
		bool hide_controls();
		// One press of "sound is late" (+1) or "sound is early" (-1).
		void sync_adjust(int dir);

		// The picture's delay for this receiver, in ms.
		int& sync_ms();

		Playback&                  playback_;
		AppSettings&               settings_;
		std::shared_ptr<ApiClient> api_;
		std::string                film_id_, film_server_;
		// Bumped per film, so an answer for the previous one is dropped.
		unsigned                   gen_=0;
		bool                       fullscreen_=false;
		// Where the last motion event put the pointer.
		double                     pointer_x_=-1, pointer_y_=-1;

		Gtk::Picture   picture_;
		Gtk::Label     missing_;
		// In place of the picture while a receiver plays the film.
		Gtk::Label     casting_;
		Gtk::Label     caption_;
		Gtk::Revealer  top_, bottom_;
		Gtk::Box       bar_;
		Gtk::Button    close_, back_, play_, forward_, full_;
		Gtk::Button    chapter_prev_, chapter_next_;
		Gtk::Label     chapter_now_;
		Gtk::MenuButton captions_button_;
		Gtk::Popover   captions_popover_;
		Gtk::ListBox   captions_list_;
		// The chapters panel, at the right edge rather than in a popover:
		// placing a marker means seeking and watching, and a popover
		// closes on the first click elsewhere.
		Gtk::ToggleButton chapters_button_;
		Gtk::Revealer  panel_;
		Gtk::Box       panel_box_, panel_head_, panel_foot_;
		Gtk::Label     panel_title_, panel_msg_;
		Gtk::Button    edit_, panel_close_, add_, cancel_, save_;
		Gtk::ScrolledWindow panel_scroll_;
		Gtk::ListBox   chapters_list_;
		// Shown while a cast film's picture plays here.
		Gtk::MenuButton sync_button_;
		Gtk::Popover   sync_popover_;
		Gtk::Box       sync_box_;
		Gtk::Button    sync_later_, sync_earlier_;
		Gtk::Label     sync_value_;
		// The web client's staircase: the step halves on every change of
		// direction, and grows again after three presses the same way.
		int            sync_step_=0, sync_dir_=0, sync_run_=0;
		sigc::connection sync_busy_;

		// As the server last gave them; prev/next and the "now" label go
		// by these, not by a draft half typed.
		std::vector<Chapter>     chapters_;
		int                      chapter_=-1;
		// getChapters' "writable" and "source".
		bool                     writable_=false;
		std::string              source_;
		bool                     editing_=false, saving_=false;
		std::vector<Chapter>     draft_;
		// One per draft row, for focusing the name of a marker just added.
		std::vector<Gtk::Entry*> name_entries_;
		// Bumped per fill_panel(), so a handler of a replaced row is ignored.
		unsigned                 panel_gen_=0;
		sigc::connection         fill_idle_;
		// getVideoInfo's caption ids, in menu order after "Off".
		std::vector<std::string> caption_ids_;
		std::vector<Cue>         cues_;
		// The caption's size in pixels, last set from the view's height.
		int                      caption_px_=0;

		sigc::connection timer_, hide_;
};

// The cues of a WebVTT file, tags stripped; what getCaptions sends.
std::vector<VideoView::Cue> parse_vtt(const std::string& text);
