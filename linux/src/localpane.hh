#pragma once

#include "panes.hh"

// Music folders on this machine, the Library's third source. Empty until
// local folders can be configured.
class LocalPane : public Pane {
	public:
		explicit LocalPane(CoverStore& covers);

		void load();
		SourceSwitch& source_switch();

	protected:
		void bind(RowWidget& w, const ListRow& row) override;

	private:
		SourceSwitch source_;
};
