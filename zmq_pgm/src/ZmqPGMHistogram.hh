//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// histograms.
//
// Copyright (c) 2009-2010 Miru Limited.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 2.1 of the License, or (at your option) any later version.
//
// This library is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this library; if not, write to the Free Software
// Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

#ifndef ZmqPGMHistogram_HH
#define ZmqPGMHistogram_HH

#include <zof/ZuDerive.hh>
#include <zof/ZuSpan.hh>
#include <zof/ZuString.hh>

#include <zof/ZmList.hh>
#include <zof/ZmLock.hh>

#include <zof/ZtArray.hh>

#include <zof/ZmqPGMTypes.hh>
#include <zof/ZmqPGMTime.hh>

namespace Zmq::PGMImpl {

using Sample = int;
using Count = int;

inline constexpr unsigned HistogramBuckets = 50;

struct SampleSet {
  Count		counts[HistogramBuckets]{};
  int64_t	sum = 0;
  int64_t	square_sum = 0;

  void accumulate(Sample value, Count count, unsigned i);
  Count total_count() const;
};

ZuDerive(HistogramText, (ZtArray<char, ZtArrayHeapID<"Zmq.PGM.HistogramText">>));

class Histogram;
struct HistogramLink {
  Histogram *histogram = nullptr;
};
ZmListDerive(Histograms, HistogramLink,
  ZmListNode<HistogramLink, ZmListShadow<ZmListLock<ZmLock>>>);

class Histogram {
public:
  Histogram(ZuCSpan name, Sample minimum);
  ~Histogram();
  void add(int value);
  void write_html_graph(HistogramText *string);

private:
  unsigned bucket_index(Sample value) const;
  void write_ascii(ZuCSpan newline, HistogramText *output);
  void write_ascii_header(SampleSet *samples, Count count, HistogramText *output);
  double get_peak_bucket_size(const SampleSet *samples) const;
  double get_bucket_size(Count current, unsigned i) const;
  HistogramText get_ascii_bucket_range(unsigned i);

  ZuCSpan		m_name;
  Sample		m_ranges[HistogramBuckets + 1]{};
  SampleSet		m_sample;
  ZmLock		m_lock;
  Histograms::Node	m_link;
};

template <ZuString Name> inline void histogramCount(Count value)
{
#ifdef USE_HISTOGRAMS
  static Histogram counter{Name, 1};
  counter.add(value);
#endif
}

template <ZuString Name> inline void histogramTime(Time value)
{
#ifdef USE_HISTOGRAMS
  static Histogram counter{Name, fromMS(1)};
  counter.add(toMS(value));
#endif
}

void histogramWriteHtmlGraphAll(HistogramText *);

} // namespace Zmq::PGMImpl

#endif /* ZmqPGMHistogram_HH */
