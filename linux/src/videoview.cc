#include "videoview.hh"
#include "apiclient.hh"
#include "jsonread.hh"
#include "model.hh"
#include "playback.hh"
#include "settings.hh"
#include "stamp.hh"

#include <gdk/gdkkeysyms.h>
#include <glibmm/main.h>
#include <pangomm/attrlist.h>
#include <gtkmm/alertdialog.h>
#include <gtkmm/eventcontrollerfocus.h>
#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/window.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>

namespace {
	const unsigned hide_after_ms = 3000;
	const double   skip_seconds  = 10;
	// "Previous chapter" past this far into one restarts it instead, as
	// "previous track" does.
	const double   restart_after = 3;
	// A seek lands a little before its target; still that chapter.
	const double   chapter_slack = 0.25;
	// Below this the smallest setting in a small window is unreadable.
	const int      caption_min_px = 14;
	// The sync staircase, in ms. 400 is unmistakable on the first press; 25
	// is below a frame. An amplifier's DSP puts the useful range well to
	// the positive side.
	const int      sync_step_start = 400;
	const int      sync_step_min   = 25;
	const int      sync_min_ms     = -1000;
	const int      sync_max_ms     = 3000;
	// The buttons rest while the picture moves, so nobody adjusts into a
	// picture that has not arrived yet.
	const unsigned sync_busy_ms    = 1000;

	// "01:02:03.456" or "02:03.456", in seconds; -1 when it is neither.
	double vtt_time(const std::string& s)
		{
		double parts[3] = {0, 0, 0};
		int n = 0;
		std::istringstream in(s);
		std::string field;
		while(n<3 && std::getline(in, field, ':')) {
			try {
				parts[n++] = std::stod(field);
				}
			catch(const std::exception& e) {
				std::cout << stamp() << "WebVTT: bad time '" << s << "': " << e.what() << std::endl;
				return -1;
				}
			}
		if(n==2) return parts[0]*60 + parts[1];
		if(n==3) return parts[0]*3600 + parts[1]*60 + parts[2];
		return -1;
		}

	std::string strip_markup(const std::string& line)
		{
		std::string out;
		bool tag = false;
		for(char c: line) {
			if(c=='<')      tag = true;
			else if(c=='>') tag = false;
			else if(!tag)   out += c;
			}
		for(auto [from, to]: {std::pair{"&lt;", "<"}, {"&gt;", ">"}, {"&nbsp;", " "}, {"&amp;", "&"}}) {
			size_t at;
			while((at = out.find(from))!=std::string::npos)
				out.replace(at, std::string(from).size(), to);
			}
		return out;
		}

	Gtk::Button& icon_button(Gtk::Button& b, const char *icon, const char *tip)
		{
		b.set_icon_name(icon);
		b.set_tooltip_text(tip);
		b.add_css_class("flat");
		return b;
		}

	// H:MM:SS past an hour, M:SS below; format_duration() is the same but
	// for the fraction, which a marker keeps on disk and here.
	std::string chapter_time(double secs)
		{
		return format_duration(int(std::max(0.0, secs)));
		}

	// The inverse, also taking bare seconds and a fraction. False for
	// anything else, so a typo is marked rather than moving the marker.
	bool parse_chapter_time(const std::string& text, double& out)
		{
		std::string t = text;
		t.erase(0, t.find_first_not_of(" \t"));
		t.erase(t.find_last_not_of(" \t")+1);
		if(t.empty()) return false;
		double total = 0;
		int parts = 0;
		size_t pos = 0;
		while(true) {
			size_t colon = t.find(':', pos);
			std::string part = t.substr(pos, colon==std::string::npos ? std::string::npos : colon-pos);
			if(part.empty() || part.find_first_not_of("0123456789.")!=std::string::npos
			   || std::count(part.begin(), part.end(), '.')>1 || part==".")
				return false;
			// A fraction only on the seconds.
			if(colon!=std::string::npos && part.find('.')!=std::string::npos) return false;
			total = total*60 + std::stod(part);
			if(++parts>3) return false;
			if(colon==std::string::npos) break;
			pos = colon+1;
			}
		out = total;
		return true;
		}

	long long chapter_ms(double secs)
		{
		return std::llround(secs*1000);
		}

	// One line of a chapter file, as the server reads one off disk:
	// HH:MM:SS.mmm and the name.
	std::string chapter_line(double start, const std::string& name)
		{
		long long ms = chapter_ms(std::max(0.0, start));
		char buf[32];
		std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld.%03lld",
		              ms/3600000, (ms/60000)%60, (ms/1000)%60, ms%1000);
		std::string line = buf;
		if(!name.empty()) line += " " + name;
		return line + "\n";
		}
}

std::vector<VideoView::Cue> parse_vtt(const std::string& text)
	{
	std::vector<VideoView::Cue> cues;
	std::istringstream in(text);
	std::string line;
	VideoView::Cue *cue = nullptr;
	while(std::getline(in, line)) {
		if(!line.empty() && line.back()=='\r') line.pop_back();
		if(line.empty()) {
			cue = nullptr;
			continue;
			}
		size_t arrow = line.find("-->");
		if(arrow!=std::string::npos) {
			// Settings such as "line:90%" may follow the end time.
			std::istringstream times(line.substr(arrow+3));
			std::string end;
			times >> end;
			std::istringstream first(line.substr(0, arrow));
			std::string start;
			first >> start;
			double a = vtt_time(start), b = vtt_time(end);
			if(a<0 || b<0) continue;
			cues.push_back({a, b, ""});
			cue = &cues.back();
			continue;
			}
		if(cue) {
			if(!cue->text.empty()) cue->text += '\n';
			cue->text += strip_markup(line);
			}
		}
	return cues;
	}

VideoView::VideoView(Playback& playback, AppSettings& settings)
	: playback_(playback), settings_(settings),
	  bar_(Gtk::Orientation::HORIZONTAL, 6),
	  sync_box_(Gtk::Orientation::VERTICAL, 6)
	{
	add_css_class("video");
	set_focusable(true);

	picture_.set_content_fit(Gtk::ContentFit::CONTAIN);
	picture_.set_hexpand(true);
	picture_.set_vexpand(true);
	if(GdkPaintable *p = playback_.paintable())
		picture_.set_paintable(Glib::wrap(p, true));
	set_child(picture_);

	missing_.set_text("No video output: GStreamer's gtk4paintablesink is not installed.");
	missing_.add_css_class("caption");
	missing_.set_visible(playback_.paintable()==nullptr);
	missing_.set_valign(Gtk::Align::CENTER);
	add_overlay(missing_);

	casting_.add_css_class("caption");
	casting_.set_valign(Gtk::Align::CENTER);
	casting_.set_visible(false);
	add_overlay(casting_);

	caption_.add_css_class("caption");
	caption_.set_wrap(true);
	caption_.set_justify(Gtk::Justification::CENTER);
	caption_.set_halign(Gtk::Align::CENTER);
	caption_.set_valign(Gtk::Align::END);
	caption_.set_margin_bottom(90);
	caption_.set_visible(false);
	caption_.set_can_target(false);
	add_overlay(caption_);

	icon_button(close_, "gd-close-symbolic", "Close");
	close_.set_halign(Gtk::Align::END);
	close_.set_margin(8);
	top_.set_child(close_);
	top_.set_valign(Gtk::Align::START);
	top_.set_halign(Gtk::Align::END);
	top_.set_transition_type(Gtk::RevealerTransitionType::CROSSFADE);
	add_overlay(top_);

	icon_button(chapter_prev_, "gd-skip-previous-symbolic", "Previous chapter");
	icon_button(chapter_next_, "gd-skip-next-symbolic",     "Next chapter");
	icon_button(back_,    "gd-replay-10-symbolic",  "Back 10 seconds");
	icon_button(play_,    "gd-play-symbolic",       "Play");
	icon_button(forward_, "gd-forward-10-symbolic", "Forward 10 seconds");
	icon_button(full_,    "gd-fullscreen-symbolic", "Fullscreen");
	bar_.add_css_class("video-controls");
	bar_.append(chapter_prev_);
	bar_.append(back_);
	bar_.append(play_);
	bar_.append(forward_);
	bar_.append(chapter_next_);
	chapter_now_.add_css_class("chapter-now");
	chapter_now_.set_hexpand(true);
	chapter_now_.set_xalign(0);
	chapter_now_.set_margin_start(12);
	chapter_now_.set_ellipsize(Pango::EllipsizeMode::END);
	bar_.append(chapter_now_);

	chapters_button_.set_icon_name("gd-chapters-symbolic");
	chapters_button_.set_tooltip_text("Chapters");
	chapters_button_.add_css_class("flat");
	chapters_button_.set_visible(false);
	bar_.append(chapters_button_);

	captions_button_.set_icon_name("gd-captions-symbolic");
	captions_button_.set_tooltip_text("Subtitles");
	captions_button_.add_css_class("flat");
	captions_button_.set_direction(Gtk::ArrowType::UP);
	auto scroll = Gtk::make_managed<Gtk::ScrolledWindow>();
	scroll->set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
	scroll->set_propagate_natural_height(true);
	scroll->set_max_content_height(400);
	captions_list_.add_css_class("navigation-sidebar");
	scroll->set_child(captions_list_);
	captions_popover_.set_child(*scroll);
	captions_button_.set_popover(captions_popover_);
	captions_button_.set_visible(false);
	bar_.append(captions_button_);
	sync_button_.set_icon_name("gd-av-timer-symbolic");
	sync_button_.set_tooltip_text("Audio/video sync");
	sync_button_.add_css_class("flat");
	sync_button_.set_direction(Gtk::ArrowType::UP);
	sync_button_.set_visible(false);
	auto sync_title = Gtk::make_managed<Gtk::Label>("Press what you hear");
	sync_title->add_css_class("dim-label");
	sync_later_.set_label("Sound is late");
	sync_earlier_.set_label("Sound is early");
	sync_box_.set_margin(6);
	sync_box_.append(*sync_title);
	sync_box_.append(sync_later_);
	sync_box_.append(sync_earlier_);
	sync_box_.append(sync_value_);
	sync_popover_.set_child(sync_box_);
	sync_button_.set_popover(sync_popover_);
	bar_.append(sync_button_);
	bar_.append(full_);
	panel_title_.set_text("Chapters");
	panel_title_.set_hexpand(true);
	panel_title_.set_xalign(0);
	panel_title_.add_css_class("heading");
	icon_button(edit_,        "gd-edit-symbolic",  "Edit chapters");
	icon_button(panel_close_, "gd-close-symbolic", "Close");
	panel_head_.set_orientation(Gtk::Orientation::HORIZONTAL);
	panel_head_.set_spacing(4);
	panel_head_.append(panel_title_);
	panel_head_.append(edit_);
	panel_head_.append(panel_close_);

	chapters_list_.add_css_class("navigation-sidebar");
	panel_scroll_.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
	panel_scroll_.set_vexpand(true);
	panel_scroll_.set_child(chapters_list_);

	add_.set_icon_name("gd-add-symbolic");
	add_.set_tooltip_text("Add a marker at the current position");
	add_.add_css_class("flat");
	panel_msg_.set_hexpand(true);
	panel_msg_.set_xalign(0);
	panel_msg_.set_wrap(true);
	panel_msg_.add_css_class("dim-label");
	cancel_.set_label("Cancel");
	save_.set_label("Save");
	save_.add_css_class("suggested-action");
	panel_foot_.set_orientation(Gtk::Orientation::HORIZONTAL);
	panel_foot_.set_spacing(6);
	panel_foot_.append(add_);
	panel_foot_.append(panel_msg_);
	panel_foot_.append(cancel_);
	panel_foot_.append(save_);

	panel_box_.set_orientation(Gtk::Orientation::VERTICAL);
	panel_box_.set_spacing(6);
	panel_box_.add_css_class("chapters-panel");
	panel_box_.set_size_request(380, -1);
	panel_box_.append(panel_head_);
	panel_box_.append(panel_scroll_);
	panel_box_.append(panel_foot_);
	panel_.set_child(panel_box_);
	panel_.set_transition_type(Gtk::RevealerTransitionType::SLIDE_LEFT);
	panel_.set_halign(Gtk::Align::END);
	panel_.set_valign(Gtk::Align::FILL);
	// Clear of the close button above and the control bar below.
	panel_.set_margin_top(64);
	panel_.set_margin_bottom(72);
	panel_.set_margin_end(12);
	add_overlay(panel_);

	bottom_.set_child(bar_);
	bottom_.set_valign(Gtk::Align::END);
	bottom_.set_transition_type(Gtk::RevealerTransitionType::CROSSFADE);
	add_overlay(bottom_);

	close_.signal_clicked().connect([this]() { signal_close.emit(); });
	back_.signal_clicked().connect([this]() { playback_.seek(playback_.position()-skip_seconds); });
	forward_.signal_clicked().connect([this]() { playback_.seek(playback_.position()+skip_seconds); });
	play_.signal_clicked().connect([this]() { playback_.toggle(); });
	full_.signal_clicked().connect([this]() { signal_fullscreen.emit(); });
	chapter_prev_.signal_clicked().connect(sigc::mem_fun(*this, &VideoView::chapter_prev));
	chapter_next_.signal_clicked().connect(sigc::mem_fun(*this, &VideoView::chapter_next));
	sync_later_.signal_clicked().connect([this]() { sync_adjust(+1); });
	sync_earlier_.signal_clicked().connect([this]() { sync_adjust(-1); });

	chapters_list_.signal_row_activated().connect([this](Gtk::ListBoxRow *row) {
		size_t i = size_t(row->get_index());
		if(!editing_ && i<chapters_.size()) playback_.seek(chapters_[i].start);
		});
	chapters_button_.signal_toggled().connect([this]() {
		panel_.set_reveal_child(chapters_button_.get_active());
		});
	panel_close_.signal_clicked().connect([this]() { chapters_button_.set_active(false); });
	edit_.signal_clicked().connect(sigc::mem_fun(*this, &VideoView::edit_clicked));
	add_.signal_clicked().connect(sigc::mem_fun(*this, &VideoView::add_chapter));
	cancel_.signal_clicked().connect([this]() { set_editing(false); });
	save_.signal_clicked().connect(sigc::mem_fun(*this, &VideoView::save_chapters));
	captions_list_.signal_row_activated().connect([this](Gtk::ListBoxRow *row) {
		select_caption(row->get_index());
		captions_popover_.popdown();
		});

	playback_.signal_state.connect([this](bool playing) {
		play_.set_icon_name(playing ? "gd-pause-symbolic" : "gd-play-symbolic");
		play_.set_tooltip_text(playing ? "Pause" : "Play");
		poke();
		});

	auto motion = Gtk::EventControllerMotion::create();
	// Hiding the controls and the cursor changes what is under the pointer,
	// and GTK answers that with a motion event at the same spot; only a
	// pointer that really moved brings them back.
	motion->signal_motion().connect([this](double x, double y) {
		if(x==pointer_x_ && y==pointer_y_) return;
		pointer_x_ = x;
		pointer_y_ = y;
		poke();
		});
	add_controller(motion);
	auto click = Gtk::GestureClick::create();
	click->signal_pressed().connect([this](int n, double, double) {
		if(n==2) signal_fullscreen.emit();
		});
	picture_.add_controller(click);

	timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &VideoView::tick), 100);
	poke();
	}

VideoView::~VideoView()
	{
	timer_.disconnect();
	hide_.disconnect();
	sync_busy_.disconnect();
	fill_idle_.disconnect();
	}

void VideoView::show_film(const Song& film, std::shared_ptr<ApiClient> api)
	{
	if(film.ref.id==film_id_ && api==api_) return;
	film_id_     = film.ref.id;
	film_server_ = film.ref.server;
	api_         = std::move(api);
	unsigned gen = ++gen_;
	// The calibration starts coarse again; the delay itself is the
	// receiver's and is kept.
	sync_step_ = sync_step_start;
	sync_dir_  = sync_run_ = 0;
	chapters_.clear();
	chapter_ = -1;
	signal_chapter.emit(-1);
	// A draft is of one film; the panel's being open is the viewer's.
	writable_ = saving_ = editing_ = false;
	source_.clear();
	draft_.clear();
	caption_ids_.clear();
	cues_.clear();
	caption_.set_visible(false);
	fill_chapters();
	while(auto row = captions_list_.get_row_at_index(0))
		captions_list_.remove(*row);
	captions_button_.set_visible(false);
	if(!api_) return;

	api_->call("getVideoInfo", {{"id", film_id_}}, [this, gen](const ApiResult& r) {
		if(gen!=gen_) return;
		if(!r.ok) {
			std::cout << stamp() << "getVideoInfo failed: " << r.error << std::endl;
			return;
			}
		const auto& caps = jsub(jsub(r.body, "videoInfo"), "captions");
		if(!caps.is_array() || caps.empty()) return;
		auto off = Gtk::make_managed<Gtk::Label>("Off");
		off->set_xalign(0);
		captions_list_.append(*off);
		for(const auto& c: caps) {
			std::string name = jstr(c, "name");
			auto label = Gtk::make_managed<Gtk::Label>(name.empty() ? "Subtitles" : name);
			label->set_xalign(0);
			captions_list_.append(*label);
			caption_ids_.push_back(jstr(c, "id"));
			}
		captions_list_.select_row(*captions_list_.get_row_at_index(0));
		captions_button_.set_visible(true);
		});

	api_->call("getChapters", {{"id", film_id_}}, [this, gen](const ApiResult& r) {
		if(gen!=gen_) return;
		if(!r.ok) {
			std::cout << stamp() << "getChapters failed: " << r.error << std::endl;
			return;
			}
		read_chapters(jsub(r.body, "chapters"));
		fill_chapters();
		});
	}

void VideoView::set_fullscreen(bool on)
	{
	fullscreen_ = on;
	full_.set_icon_name(on ? "gd-fullscreen-exit-symbolic" : "gd-fullscreen-symbolic");
	full_.set_tooltip_text(on ? "Leave fullscreen" : "Fullscreen");
	grab_focus();
	}

void VideoView::select_caption(int row)
	{
	if(auto r = captions_list_.get_row_at_index(row))
		captions_list_.select_row(*r);
	// Remembered there for a receiver, which draws its own; the cues are
	// still fetched, for when the film comes back here.
	playback_.set_caption(row);
	cues_.clear();
	caption_.set_visible(false);
	if(row<=0 || size_t(row)>caption_ids_.size() || !api_) return;
	unsigned gen = gen_;
	api_->text("getCaptions", {{"id", film_id_}, {"captionId", caption_ids_[size_t(row-1)]}},
		[this, gen](bool ok, const std::string& body) {
			if(gen!=gen_) return;
			if(!ok) {
				std::cout << stamp() << "getCaptions failed" << std::endl;
				return;
				}
			cues_ = parse_vtt(body);
			std::cout << stamp() << "Subtitles: " << cues_.size() << " cues" << std::endl;
			});
	}

void VideoView::fill_chapters()
	{
	bool any = !chapters_.empty();
	// Also with none, where they may be added, so a concert not yet
	// marked has a way in.
	bool offer = any || writable_;
	chapters_button_.set_visible(offer);
	if(!offer) chapters_button_.set_active(false);
	chapter_prev_.set_visible(any);
	chapter_next_.set_visible(any);
	chapter_now_.set_visible(any);
	// Never a value of chapter_at(), so the update below redraws whatever
	// the old list showed.
	chapter_ = -2;
	update_chapter();
	fill_panel();
	}

void VideoView::read_chapters(const nlohmann::json& ch)
	{
	chapters_.clear();
	const auto& list = jsub(ch, "chapter");
	if(list.is_array())
		for(const auto& c: list)
			chapters_.push_back({jnum(c, "start"), jstr(c, "name")});
	const auto& w = jsub(ch, "writable");
	writable_ = w.is_boolean() && w.get<bool>();
	source_   = jstr(ch, "source");
	}

void VideoView::fill_panel()
	{
	fill_idle_.disconnect();
	++panel_gen_;
	unsigned gen = panel_gen_;
	name_entries_.clear();
	while(auto row = chapters_list_.get_row_at_index(0))
		chapters_list_.remove(*row);
	edit_.set_visible(writable_);
	edit_.set_tooltip_text(editing_ ? "Stop editing" : "Edit chapters");
	if(editing_) edit_.add_css_class("accent");
	else         edit_.remove_css_class("accent");
	panel_foot_.set_visible(editing_);
	// Reading, a row is a place to jump to; only editing makes it fields,
	// so a stray click over a playing film cannot move a marker.
	chapters_list_.set_selection_mode(editing_ ? Gtk::SelectionMode::NONE : Gtk::SelectionMode::SINGLE);
	const auto& list = editing_ ? draft_ : chapters_;
	for(size_t i=0; i<list.size(); ++i) {
		const auto& c = list[i];
		// The server leaves an empty name empty, so a save cannot write a
		// placeholder into the file; drawing one is ours to do.
		std::string placeholder = "Chapter " + std::to_string(i+1);
		auto box = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, editing_ ? 4 : 12);
		if(!editing_) {
			auto name  = Gtk::make_managed<Gtk::Label>(c.name.empty() ? placeholder : c.name);
			auto start = Gtk::make_managed<Gtk::Label>(chapter_time(c.start));
			name->set_xalign(0);
			name->set_hexpand(true);
			name->set_ellipsize(Pango::EllipsizeMode::END);
			start->add_css_class("dim-label");
			start->add_css_class("numeric");
			box->append(*name);
			box->append(*start);
			chapters_list_.append(*box);
			continue;
			}
		auto jump = Gtk::make_managed<Gtk::Button>();
		icon_button(*jump, "gd-play-symbolic", "Play from here");
		jump->signal_clicked().connect([this, gen, i]() {
			if(gen==panel_gen_ && i<draft_.size()) playback_.seek(draft_[i].start);
			});
		auto time = Gtk::make_managed<Gtk::Entry>();
		time->set_text(chapter_time(c.start));
		time->set_width_chars(8);
		time->set_max_width_chars(8);
		time->add_css_class("numeric");
		// On Enter or on leaving the field, not per keystroke: the list
		// re-sorts when a time moves, which would take the field away
		// mid-typing.
		auto apply = [this, gen, i, time]() {
			if(gen!=panel_gen_ || i>=draft_.size()) return;
			double t;
			if(!parse_chapter_time(time->get_text().raw(), t)) {
				time->add_css_class("error");
				return;
				}
			time->remove_css_class("error");
			// Shown whole seconds; an untouched field must not round away
			// the fraction a marker has.
			if(time->get_text().raw()==chapter_time(draft_[i].start)) return;
			move_chapter(i, t);
			};
		time->signal_activate().connect(apply);
		auto focus = Gtk::EventControllerFocus::create();
		focus->signal_leave().connect(apply);
		time->add_controller(focus);
		auto name = Gtk::make_managed<Gtk::Entry>();
		name->set_text(c.name);
		name->set_placeholder_text(placeholder);
		name->set_hexpand(true);
		name->signal_changed().connect([this, gen, i, name]() {
			if(gen!=panel_gen_ || i>=draft_.size()) return;
			draft_[i].name = name->get_text().raw();
			update_footer();
			});
		name_entries_.push_back(name);
		auto here = Gtk::make_managed<Gtk::Button>();
		icon_button(*here, "gd-my-location-symbolic", "Move to the current position");
		here->signal_clicked().connect([this, gen, i]() {
			if(gen==panel_gen_ && i<draft_.size()) move_chapter(i, std::max(0.0, playback_.position()));
			});
		auto del = Gtk::make_managed<Gtk::Button>();
		icon_button(*del, "gd-delete-symbolic", "Remove this marker");
		del->signal_clicked().connect([this, gen, i]() {
			if(gen!=panel_gen_ || i>=draft_.size()) return;
			draft_.erase(draft_.begin()+long(i));
			queue_fill_panel();
			});
		box->append(*jump);
		box->append(*time);
		box->append(*name);
		box->append(*here);
		box->append(*del);
		chapters_list_.append(*box);
		if(auto row = chapters_list_.get_row_at_index(int(i)))
			row->set_activatable(false);
		}
	if(!editing_ && chapter_>=0)
		if(auto row = chapters_list_.get_row_at_index(chapter_))
			chapters_list_.select_row(*row);
	update_footer();
	}

void VideoView::queue_fill_panel(int focus_row)
	{
	fill_idle_.disconnect();
	fill_idle_ = Glib::signal_idle().connect([this, focus_row]() {
		fill_panel();
		if(focus_row>=0 && size_t(focus_row)<name_entries_.size())
			name_entries_[size_t(focus_row)]->grab_focus();
		return false;
		});
	}

bool VideoView::dirty() const
	{
	if(draft_.size()!=chapters_.size()) return true;
	for(size_t i=0; i<draft_.size(); ++i)
		if(chapter_ms(draft_[i].start)!=chapter_ms(chapters_[i].start) || draft_[i].name!=chapters_[i].name)
			return true;
	return false;
	}

void VideoView::update_footer()
	{
	bool d = editing_ && dirty();
	save_.set_sensitive(d && !saving_);
	cancel_.set_sensitive(!saving_);
	add_.set_sensitive(!saving_);
	if(saving_)
		panel_msg_.set_text("Saving\u2026");
	else if(d)
		panel_msg_.set_text("Unsaved changes");
	else
		panel_msg_.set_text(source_=="container" ? "From the video file" : "");
	}

void VideoView::set_editing(bool on)
	{
	editing_ = on && writable_;
	// Entering starts from what is saved; leaving drops the draft, which
	// is what Cancel means.
	draft_ = editing_ ? chapters_ : std::vector<Chapter>{};
	queue_fill_panel();
	}

void VideoView::edit_clicked()
	{
	if(!editing_) {
		set_editing(true);
		return;
		}
	if(!dirty()) {
		set_editing(false);
		return;
		}
	// Never silently: marking up a concert can be minutes of work, and
	// this button sits beside Close.
	auto window = dynamic_cast<Gtk::Window*>(get_root());
	if(!window) return;
	auto dialog = Gtk::AlertDialog::create("Unsaved changes");
	dialog->set_detail("Discard the unsaved chapter changes?");
	dialog->set_buttons({"Keep editing", "Discard"});
	dialog->set_cancel_button(0);
	dialog->set_default_button(0);
	unsigned gen = gen_;
	dialog->choose(*window, [this, dialog, gen](Glib::RefPtr<Gio::AsyncResult>& res) {
		int button = 0;
		try {
			button = dialog->choose_finish(res);
			}
		catch(const Glib::Error& e) {
			// Dismissed: the same as Keep editing.
			std::cout << stamp() << "Discard chapters dialog: " << e.what() << std::endl;
			}
		if(button==1 && gen==gen_) set_editing(false);
		});
	}

void VideoView::move_chapter(size_t i, double start)
	{
	Chapter c = draft_[i];
	c.start = start;
	draft_.erase(draft_.begin()+long(i));
	// After any marker at the same time, as the server's stable sort puts
	// a later line.
	auto at = std::upper_bound(draft_.begin(), draft_.end(), start,
		[](double t, const Chapter& o) { return t<o.start; });
	draft_.insert(at, c);
	queue_fill_panel();
	}

void VideoView::add_chapter()
	{
	if(!editing_) return;
	// The clock read once: it moves while the playing film is being marked.
	double start = std::max(0.0, playback_.position());
	auto at = std::upper_bound(draft_.begin(), draft_.end(), start,
		[](double t, const Chapter& o) { return t<o.start; });
	int index = int(at-draft_.begin());
	draft_.insert(at, {start, ""});
	queue_fill_panel(index);
	}

void VideoView::save_chapters()
	{
	if(!api_ || !editing_ || saving_) return;
	std::string text;
	for(const auto& c: draft_)
		text += chapter_line(c.start, c.name);
	saving_ = true;
	update_footer();
	unsigned gen = gen_;
	api_->post_text("saveChapters", {{"id", film_id_}}, text, [this, gen](const ApiResult& r) {
		if(gen!=gen_) return;
		saving_ = false;
		if(!r.ok) {
			// Logged by the client; the draft stays for another try.
			update_footer();
			panel_msg_.set_text("Could not save: " + r.error);
			return;
			}
		// The reply rather than the draft: the server sorts, and drops a
		// line it cannot read, so anything else would describe a file
		// that is not the one on disk.
		const auto& ch = jsub(r.body, "chapters");
		read_chapters(ch);
		editing_ = false;
		draft_.clear();
		fill_chapters();
		signal_chapters_saved.emit(ItemRef{film_server_, film_id_}, jsub(ch, "chapter"));
		});
	}

int VideoView::chapter_at(double seconds) const
	{
	int at = -1;
	for(size_t i=0; i<chapters_.size(); ++i)
		if(chapters_[i].start<=seconds+chapter_slack) at = int(i);
	return at;
	}

void VideoView::chapter_prev()
	{
	double pos = playback_.position();
	int i = chapter_at(pos);
	if(i<0)
		playback_.seek(0);
	else if(i==0 || pos-chapters_[size_t(i)].start>restart_after)
		playback_.seek(chapters_[size_t(i)].start);
	else
		playback_.seek(chapters_[size_t(i-1)].start);
	poke();
	}

void VideoView::chapter_next()
	{
	double pos = playback_.position();
	for(const auto& c: chapters_)
		if(c.start>pos+chapter_slack) {
			playback_.seek(c.start);
			break;
			}
	poke();
	}

void VideoView::update_chapter()
	{
	int i = chapter_at(playback_.position());
	if(i==chapter_) return;
	chapter_ = i;
	if(i>=0) {
		const auto& name = chapters_[size_t(i)].name;
		chapter_now_.set_text(name.empty() ? "Chapter " + std::to_string(i+1) : name);
		}
	else
		chapter_now_.set_text("");
	// The draft's rows need not line up with the saved list.
	if(!editing_) {
		auto row = i>=0 ? chapters_list_.get_row_at_index(i) : nullptr;
		if(row) chapters_list_.select_row(*row);
		else    chapters_list_.unselect_all();
		}
	signal_chapter.emit(i);
	}

bool VideoView::tick()
	{
	if(!get_mapped()) return true;
	update_chapter();
	auto& caster = playback_.caster();
	bool local = playback_.picture_local();
	bool cast  = caster.active() && !local;
	picture_.set_opacity(cast ? 0 : 1);
	missing_.set_visible(!cast && playback_.paintable()==nullptr);
	casting_.set_visible(cast);
	sync_button_.set_visible(local);
	if(local) {
		auto d = settings_.cast_sync_ms.find(caster.device().id);
		int ms = d==settings_.cast_sync_ms.end() ? 0 : d->second;
		sync_value_.set_text(std::to_string(ms) + " ms");
		}
	if(cast) casting_.set_text("Playing on " + caster.device_name());
	if(playback_.cast_picture()) {
		caption_.set_visible(false);
		return true;
		}
	size_caption();
	double pos = playback_.position();
	const Cue *now = nullptr;
	for(const auto& c: cues_)
		if(pos>=c.start && pos<c.end) {
			now = &c;
			break;
			}
	if(now && caption_.get_text().raw()!=now->text)
		caption_.set_text(now->text);
	caption_.set_visible(now!=nullptr);
	return true;
	}

void VideoView::size_caption()
	{
	// Polled from tick() rather than on a resize, which GTK 4 has no signal
	// for; it also picks up a change in the settings.
	int px = std::max(caption_min_px,
		int(get_height()*playback_.settings().subtitle_fraction()));
	if(px==caption_px_) return;
	caption_px_ = px;
	Pango::AttrList attrs;
	auto size = Pango::Attribute::create_attr_size_absolute(px*PANGO_SCALE);
	attrs.insert(size);
	caption_.set_attributes(attrs);
	}

void VideoView::poke()
	{
	top_.set_reveal_child(true);
	bottom_.set_reveal_child(true);
	set_cursor(Glib::RefPtr<Gdk::Cursor>());
	hide_.disconnect();
	hide_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &VideoView::hide_controls), hide_after_ms);
	}

bool VideoView::hide_controls()
	{
	// Paused, or with a menu open, the controls are what is being looked at.
	if(playback_.playing() && !panel_.get_reveal_child()
	   && !captions_popover_.get_visible()) {
		top_.set_reveal_child(false);
		bottom_.set_reveal_child(false);
		set_cursor("none");
		}
	return false;
	}

bool VideoView::key(guint keyval, guint, Gdk::ModifierType state)
	{
	// Ctrl+Q and the other accelerators are the application's.
	if((state & (Gdk::ModifierType::CONTROL_MASK | Gdk::ModifierType::ALT_MASK))!=Gdk::ModifierType{})
		return false;
	switch(keyval) {
		case GDK_KEY_space:
			playback_.toggle();
			return true;
		case GDK_KEY_Left:
			playback_.seek(playback_.position()-skip_seconds);
			poke();
			return true;
		case GDK_KEY_Right:
			playback_.seek(playback_.position()+skip_seconds);
			poke();
			return true;
		case GDK_KEY_f:
		case GDK_KEY_F:
			signal_fullscreen.emit();
			return true;
		case GDK_KEY_Escape:
			if(!fullscreen_) return false;
			signal_fullscreen.emit();
			return true;
		default:
			return false;
		}
	}

int& VideoView::sync_ms()
	{
	return settings_.cast_sync_ms[playback_.caster().device().id];
	}

void VideoView::sync_adjust(int dir)
	{
	if(!playback_.picture_local() || sync_busy_.connected()) return;
	// "Late" is the symptom, and late sound wants the picture held back:
	// a larger delay.
	if(sync_dir_ && dir!=sync_dir_) {
		sync_step_ = std::max(sync_step_/2, sync_step_min);
		sync_run_  = 0;
		}
	else if(++sync_run_>=3) {
		// Halving alone would let one mistaken early press cap the step
		// for the rest of the calibration.
		sync_step_ = std::min(sync_step_*2, sync_step_start);
		sync_run_  = 0;
		}
	sync_dir_ = dir;
	int& ms  = sync_ms();
	int want = std::clamp(ms + dir*sync_step_, sync_min_ms, sync_max_ms);
	if(want==ms) return;
	ms = want;
	settings_.save();
	std::cout << stamp() << "Cast: picture delay " << ms << " ms (step " << sync_step_ << " ms)" << std::endl;
	sync_later_.set_sensitive(false);
	sync_earlier_.set_sensitive(false);
	sync_busy_ = Glib::signal_timeout().connect([this]() {
		sync_later_.set_sensitive(true);
		sync_earlier_.set_sensitive(true);
		return false;
		}, sync_busy_ms);
	}
