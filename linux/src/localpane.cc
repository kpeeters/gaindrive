#include "localpane.hh"

LocalPane::LocalPane(CoverStore& covers)
	: Pane(covers, 0, false)
	{
	row_badges_ = false;
	header_.append(source_);
	}

void LocalPane::load()
	{
	clear();
	set_title("Library");
	set_empty("No local music folders yet.");
	}

SourceSwitch& LocalPane::source_switch()
	{
	return source_;
	}

void LocalPane::bind(RowWidget&, const ListRow&)
	{
	}
