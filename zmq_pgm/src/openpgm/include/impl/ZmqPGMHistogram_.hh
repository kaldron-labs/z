/* vim:ts=8:sts=8:sw=4:noai:noexpandtab
 *
 * histograms.
 *
 * Copyright (c) 2009-2010 Miru Limited.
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

#ifndef ZmqPGMHistogram__HH
#define ZmqPGMHistogram__HH

#if !defined (ZmqPGMFramework_Inside) && !defined (ZmqPGM_COMPILATION)
#	error "Only <ZmqPGMFramework_.hh> can be included directly."
#endif


#include <pgm/ZmqPGMTypes.hh>
#include <pgm/ZmqPGMTime.hh>
#include <zof/ZmList.hh>
#include <zof/ZmLock.hh>
#include <zof/ZtString.hh>

namespace Zmq::PGMImpl {

using Sample = int;
using Count = int;

struct SampleSet {
	Count		*counts;
	unsigned	counts_len;
	int64_t		sum;
	int64_t		square_sum;

	void accumulate(Sample value, Count count, unsigned i);
	Count total_count() const;
};

struct SampleSet;

using HistogramText = ZtString<ZtStringHeapID<"Zmq.PGM.HistogramText">>;

struct Histogram;
struct HistogramLink { Histogram* histogram = nullptr; };
using Histograms = ZmList<HistogramLink,
	ZmListNode<HistogramLink, ZmListShadow<ZmListLock<ZmLock>>>>;

struct Histogram {
	const char		* __restrict__ histogram_name;
	unsigned		bucket_count;
	Sample			declared_min;
	Sample			declared_max;
	Sample			* __restrict__ ranges;
	SampleSet		sample;
	bool			is_registered;
	Histograms::Node	histograms_link;

	~Histogram();
	void add(int value);
	void write_html_graph(HistogramText* __restrict__ string);
	void init();
	void set_bucket_range(unsigned i, Sample value);
	void initialize_bucket_range();
	unsigned bucket_index(const Sample value) const;
	void accumulate(Sample value, Count count, unsigned i);
	void write_ascii(const char* __restrict__ newline, HistogramText* __restrict__ output);
	void write_ascii_header(
		SampleSet* __restrict__ sample_set,
		Count sample_count,
		HistogramText* __restrict__ output);
	double get_peak_bucket_size(const SampleSet* __restrict__ sample_set) const;
	double get_bucket_size(const Count current, const unsigned i) const;
	HistogramText get_ascii_bucket_range(unsigned i);
	void add_time(
		Time		sample_time
		) {
		add((int)ZmqPGM_TO_MSECS (sample_time));
	}

};

struct Histogram;

#define ZmqPGM_HISTOGRAM_DEFINE(name, minimum, maximum, count) \
		static Count counts[ (count) ]; \
		static Sample ranges[ (count) + 1 ]; \
		static Histogram counter = { \
			.histogram_name		= (name), \
			.bucket_count		= (count), \
			.declared_min		= (minimum), \
			.declared_max		= (maximum), \
			.ranges			= ranges, \
			.sample = { \
				.counts 		= counts, \
				.counts_len		= (count), \
				.sum			= 0, \
				.square_sum		= 0 \
			}, \
			.is_registered		= false \
		}

#ifdef USE_HISTOGRAMS

#	define ZmqPGM_HISTOGRAM_TIMES(name, sample) do { \
		ZmqPGM_HISTOGRAM_DEFINE(name, ZmqPGM_MSECS(1), ZmqPGM_SECS(10), 50); \
		if (!counter.is_registered) { \
			memset (counts, 0, sizeof(counts)); \
			memset (ranges, 0, sizeof(ranges)); \
			counter.init(); \
		} \
		counter.add_time(sample); \
	} while (0)

#	define ZmqPGM_HISTOGRAM_COUNTS(name, sample) do { \
		ZmqPGM_HISTOGRAM_DEFINE(name, 1, 1000000, 50); \
		if (!counter.is_registered) { \
			memset (counts, 0, sizeof(counts)); \
			memset (ranges, 0, sizeof(ranges)); \
			counter.init(); \
		} \
		counter.add((sample)); \
	} while (0)

#else

#	define ZmqPGM_HISTOGRAM_TIMES(name, sample)
#	define ZmqPGM_HISTOGRAM_COUNTS(name, sample)

#endif /* USE_HISTOGRAMS */



void histogramWriteHtmlGraphAll (HistogramText*);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMHistogram__HH */

/* eof */
