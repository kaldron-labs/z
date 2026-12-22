/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * Histograms.
 *
 * Copyright (c) 2009-2011 Miru Limited.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifdef ZmqPGM_HAVE_CONFIG
#	include <ZmqPGMConfig.hh>
#endif
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <impl/ZmqPGMFramework_.hh>

namespace Zmq::PGMImpl {

//#define HISTOGRAM_DEBUG


static Histograms histograms;




Histogram::~Histogram()
{
	if (is_registered) histograms.delNode(&histograms_link);
}


static void write_ascii_bucket_graph (double, double, HistogramText*);
static void write_ascii_bucket_context (int64_t, Count, int64_t, unsigned, HistogramText*);
static void write_ascii_bucket_value (Count, double, HistogramText*);


void
Histogram::add(
	int			value
	)
{
	if (value > INT_MAX)
		value = INT_MAX - 1;
	if (value < 0)
		value = 0;
	const unsigned i = bucket_index(value);
	ZmAssert(int64_t(value) >= int64_t(ranges[ i ]));
	ZmAssert(int64_t(value) < int64_t(ranges[ i + 1 ]));
	accumulate(value, 1, i);
}

void
histogramWriteHtmlGraphAll (
	HistogramText*		string
	)
{
	auto i = histograms.citer();
	while (auto node = i()) node->histogram->write_html_graph(string);
}

void
Histogram::write_html_graph(
	HistogramText*	 __restrict__ string
	)
{
	*string << "<PRE>";
	write_ascii("<BR/>", string);
	*string << "</PRE>";
}

void
SampleSet::accumulate(
	Sample		value,
	Count		count,
	unsigned		i
	)
{
	ZmAssert(1 == count || -1 == count);
	counts[ i ] += count;
	sum += count * value;
	square_sum += (count * value) * (int64_t)value;
	ZmAssert(int64_t(counts[ i ]) >= int64_t(0));
	ZmAssert(int64_t(sum) >= int64_t(0));
	ZmAssert(int64_t(square_sum) >= int64_t(0));
}

Count
SampleSet::total_count() const
{
	Count total = 0;
	for (unsigned i = 0; i < counts_len; i++)
		total += counts[ i ];
	return total;
}

void
Histogram::init()
{
	if (declared_min <= 0)
		declared_min = 1;
	ZmAssert(int64_t(declared_min) > int64_t(0));
	declared_max = INT_MAX - 1;
	ZmAssert(int64_t(declared_min) <= int64_t(declared_max));
	ZmAssert(uint64_t(1) < uint64_t(bucket_count));
	set_bucket_range(bucket_count, INT_MAX);
	initialize_bucket_range();

/* register with global list */
	histograms_link.histogram = this;
	histograms.unshiftNode(&histograms_link);
	is_registered = true;
}

void
Histogram::set_bucket_range(
	unsigned		i,
	Sample		value
	)
{
	ranges[ i ] = value;
}

void
Histogram::initialize_bucket_range()
{
	const double log_max = log ((double)declared_max);
	double log_ratio;
	double log_next;
	unsigned i = 1;
	Sample current = declared_min;

	set_bucket_range(i, current);
	while (bucket_count > ++i) {
		const double log_current = log ((double)current);
		log_ratio = (log_max - log_current) / (bucket_count - i);
		log_next = log_current + log_ratio;
#ifdef __GNUC__
		const int next = floor (exp (log_next) + 0.5);
#else
/* bad-function-cast warning in GCC */
		const int next = (int)(floor (exp (log_next) + 0.5));
#endif
		if (next > current)
			current = next;
		else
			current++;
		set_bucket_range(i, current);
	}
	ZmAssert(uint64_t(bucket_count) == uint64_t(i));
}

unsigned
Histogram::bucket_index(
	const Sample	value
	) const
{
	ZmAssert(int64_t(ranges[0]) <= int64_t(value));
	ZmAssert(int64_t(ranges[ bucket_count ]) > int64_t(value));
	unsigned under = 0;
	unsigned over = bucket_count;
	unsigned mid;

	do {
		ZmAssert(uint64_t(over) >= uint64_t(under));
		mid = ((unsigned)under + (unsigned)over) >> 1;
		if (mid == under)
			break;
		if (ranges[ mid ] <= value)
			under = mid;
		else
			over = mid;
	} while (true);
	ZmAssert(ranges[ mid ] <= value && ranges[ mid + 1] > value);
	return mid;
}

void
Histogram::accumulate(
	Sample		value,
	Count		count,
	unsigned		i
	)
{
	sample.accumulate(value, count, i);
}

void
Histogram::write_ascii(
	const char*	 __restrict__ newline,
	HistogramText*	 __restrict__ output
	)
{
	auto snapshot_countsStorage = ZmScratch(Count, sample.counts_len);
	Count* snapshot_counts = snapshot_countsStorage.data();
	SampleSet snapshot = {
		.counts		= snapshot_counts,
		.counts_len	= sample.counts_len,
		.sum		= sample.sum,
		.square_sum	= sample.square_sum
	};
	memcpy (snapshot_counts, sample.counts, sizeof(Count) * sample.counts_len);

	Count sample_count = snapshot.total_count();
	write_ascii_header(&snapshot, sample_count, output);
	*output << ZuCSpan{newline, strlen(newline)};

	double max_size = get_peak_bucket_size(&snapshot);
	unsigned largest_non_empty_bucket = bucket_count - 1;
	while (0 == snapshot.counts[ largest_non_empty_bucket ])
	{
		if (0 == largest_non_empty_bucket)
			break;
		largest_non_empty_bucket--;
	}

	int print_width = 1;
	for (unsigned i = 0; i < bucket_count; ++i)
	{
		if (snapshot.counts[ i ]) {
			const auto bucket_range = get_ascii_bucket_range(i);
			const int width = int(bucket_range.length() + 1);
			if (width > print_width)
				print_width = width;
		}
	}

	int64_t remaining = sample_count;
	int64_t past = 0;
	for (unsigned i = 0; i < bucket_count; ++i)
	{
		Count current = snapshot.counts[ i ];
		remaining -= current;
		const auto bucket_range = get_ascii_bucket_range(i);
		for (auto n = int(bucket_range.length()); n < print_width; ++n) *output << ' ';
		*output << bucket_range << ' ';
		if (0 == current &&
		    i < bucket_count - 1 &&
		    0 == snapshot.counts[ i + 1 ])
		{
			while (i < bucket_count - 1 &&
			       0 == snapshot.counts[ i + 1 ])
			{
				i++;
			}
			*output << "... ";
			*output << ZuCSpan{newline, strlen(newline)};
			continue;
		}

		const double current_size = get_bucket_size(current, i);
		write_ascii_bucket_graph (current_size, max_size, output);
		write_ascii_bucket_context (past, current, remaining, i, output);
		*output << ZuCSpan{newline, strlen(newline)};
		past += current;
	}
}

void
Histogram::write_ascii_header(
	SampleSet* __restrict__ sample_set,
	Count		   sample_count,
	HistogramText*	  __restrict__ output
	)
{
	*output << "Histogram: " << (histogram_name ? histogram_name : "(null)") <<
		" recorded " << ZuBoxed(sample_count) << " samples";
	if (sample_count > 0) {
		const double average  = (float)(sample_set->sum) / sample_count;
		const double variance = (float)(sample_set->square_sum) / sample_count
						- average * average;
		const double standard_deviation = sqrt (variance);
		*output << ", average = " << ZuBoxed(average).fp<1>() <<
			", standard deviation = " << ZuBoxed(standard_deviation).fp<1>();
	}
}

static
void
write_ascii_bucket_graph (
	double			current_size,
	double			max_size,
	HistogramText*		output
	)
{
	static const int k_line_length = 72;
	int x_count = max_size ? int(k_line_length * (current_size / max_size) + 0.5) : 0;
	int x_remainder = k_line_length - x_count;
	while (0 < x_count--)
		*output << '-';
	*output << 'O';
	while (0 < x_remainder--)
		*output << ' ';
}

static
void
write_ascii_bucket_context (
	int64_t			past,
	Count		current,
	int64_t			remaining,
	unsigned		i,
	HistogramText*		output
	)
{
	const double scaled_sum = (past + current + remaining) / 100.0;
	write_ascii_bucket_value (current, scaled_sum, output);
	if (0 < i) {
		const double percentage = scaled_sum ? past / scaled_sum : 0;
		*output << " {" << ZuBoxed(percentage).fp<1>() << "%}";
	}
}

static
void
write_ascii_bucket_value (
	Count		current,
	double			scaled_sum,
	HistogramText*		output
	)
{
	const double percentage = scaled_sum ? current / scaled_sum : 0;
	*output << " (" << ZuBoxed(current) << " = " << ZuBoxed(percentage).fp<1>() << "%)";
}

double
Histogram::get_peak_bucket_size(
	const SampleSet* __restrict__ sample_set
	) const
{
	double max_size = 0;
	for (unsigned i = 0; i < bucket_count; i++) {
		const double current_size = get_bucket_size(sample_set->counts[ i ], i);
		if (current_size > max_size)
			max_size = current_size;
	}
	return max_size;
}

double
Histogram::get_bucket_size(
	const Count	current,
	const unsigned		i
	) const
{
	ZmAssert(int64_t(ranges[ i + 1 ]) > int64_t(ranges[ i ]));
	static const double kTransitionWidth = 5;
	double denominator = ranges[ i + 1 ] - ranges[ i ];
	if (denominator > kTransitionWidth)
		denominator = kTransitionWidth;
	return current / denominator;
}

HistogramText
Histogram::get_ascii_bucket_range(
	unsigned		i
	)
{
	HistogramText result;
	result << ZuBoxed(ranges[i]);
	return result;
}

/* eof */

} // namespace Zmq::PGMImpl
