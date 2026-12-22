//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// Histograms.
//
// Copyright (c) 2009-2011 Miru Limited.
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

#include <limits.h>
#include <math.h>

#include <zof/ZuBox.hh>

#include <zof/ZmAssert.hh>
#include <zof/ZmGuard.hh>

#include <zof/ZmqPGMHistogram.hh>

namespace Zmq::PGMImpl {

static Histograms histograms;

Histogram::~Histogram()
{
  histograms.delNode(&m_link);
}

static void write_ascii_bucket_graph(double, double, HistogramText *);
static void write_ascii_bucket_context(int64_t, Count, int64_t, unsigned, HistogramText *);
static void write_ascii_bucket_value(Count, double, HistogramText *);

void Histogram::add(int value)
{
  if (value == INT_MAX)
    value = INT_MAX - 1;
  if (value < 0)
    value = 0;
  const unsigned i = bucket_index(value);
  ZmAssert(value >= m_ranges[i]);
  ZmAssert(value < m_ranges[i + 1]);
  ZmGuard<ZmLock> guard{m_lock};
  m_sample.accumulate(value, 1, i);
}

void histogramWriteHtmlGraphAll(HistogramText *string)
{
  auto i = histograms.citer();
  while (auto node = i())
    node->histogram->write_html_graph(string);
}

void Histogram::write_html_graph(HistogramText *string)
{
  *string << "<PRE>";
  write_ascii("<BR/>", string);
  *string << "</PRE>";
}

void SampleSet::accumulate(Sample value, Count count, unsigned i)
{
  ZmAssert(1 == count || -1 == count);
  counts[i] += count;
  sum += count * value;
  square_sum += (count * value) * int64_t(value);
  ZmAssert(counts[i] >= 0);
  ZmAssert(sum >= 0);
  ZmAssert(square_sum >= 0);
}

Count SampleSet::total_count() const
{
  Count total = 0;
  for (auto count : counts) total += count;
  return total;
}

Histogram::Histogram(ZuCSpan name, Sample minimum) : m_name{name}
{
  ZmAssert(minimum > 0);
  m_ranges[1] = minimum;
  m_ranges[HistogramBuckets] = INT_MAX;
  const auto logMax = log(double(INT_MAX - 1));
  for (unsigned i = 2; i < HistogramBuckets; ++i) {
    auto current = m_ranges[i - 1];
    auto logCurrent = log(double(current));
    auto ratio = (logMax - logCurrent) / (HistogramBuckets - i);
    auto next = int(floor(exp(logCurrent + ratio) + 0.5));
    m_ranges[i] = next > current ? next : current + 1;
  }

  m_link.histogram = this;
  histograms.unshiftNode(&m_link);
}

unsigned Histogram::bucket_index(const Sample value) const
{
  ZmAssert(m_ranges[0] <= value);
  ZmAssert(m_ranges[HistogramBuckets] > value);
  unsigned under = 0;
  unsigned over = HistogramBuckets;
  unsigned mid;

  do {
    ZmAssert(over >= under);
    mid = (under + over) >> 1;
    if (mid == under)
      break;
    if (m_ranges[mid] <= value)
      under = mid;
    else
      over = mid;
  } while (true);
  ZmAssert(m_ranges[mid] <= value && m_ranges[mid + 1] > value);
  return mid;
}

void Histogram::write_ascii(ZuCSpan newline, HistogramText *output)
{
  ZmGuard<ZmLock> guard{m_lock};
  auto snapshot = m_sample;
  guard.unlock();

  Count sample_count = snapshot.total_count();
  write_ascii_header(&snapshot, sample_count, output);
  *output << newline;

  double max_size = get_peak_bucket_size(&snapshot);
  int print_width = 1;
  for (unsigned i = 0; i < HistogramBuckets; ++i) {
    if (snapshot.counts[i]) {
      const auto bucket_range = get_ascii_bucket_range(i);
      const int width = int(bucket_range.length() + 1);
      if (width > print_width)
	print_width = width;
    }
  }

  int64_t remaining = sample_count;
  int64_t past = 0;
  for (unsigned i = 0; i < HistogramBuckets; ++i) {
    Count current = snapshot.counts[i];
    remaining -= current;
    const auto bucket_range = get_ascii_bucket_range(i);
    for (auto n = int(bucket_range.length()); n < print_width; ++n)
      *output << ' ';
    *output << bucket_range << ' ';
    if (!current && i < HistogramBuckets - 1 && !snapshot.counts[i + 1]) {
      while (i < HistogramBuckets - 1 && !snapshot.counts[i + 1]) {
	i++;
      }
      *output << "... ";
      *output << newline;
      continue;
    }

    const double current_size = get_bucket_size(current, i);
    write_ascii_bucket_graph(current_size, max_size, output);
    write_ascii_bucket_context(past, current, remaining, i, output);
    *output << newline;
    past += current;
  }
}

void Histogram::write_ascii_header(SampleSet *sample_set, Count sample_count,
				   HistogramText *output)
{
  *output << "Histogram: " << m_name
	  << " recorded " << ZuBoxed(sample_count) << " samples";
  if (sample_count > 0) {
    const double average = float(sample_set->sum) / sample_count;
    const double variance = float(sample_set->square_sum) / sample_count - average * average;
    const double standard_deviation = sqrt(variance);
    *output << ", average = " << ZuBoxed(average).fp<1>()
	    << ", standard deviation = " << ZuBoxed(standard_deviation).fp<1>();
  }
}

static void write_ascii_bucket_graph(double current_size, double max_size, HistogramText *output)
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

static void write_ascii_bucket_context(int64_t past, Count current, int64_t remaining, unsigned i,
				       HistogramText *output)
{
  const double scaled_sum = (past + current + remaining) / 100.0;
  write_ascii_bucket_value(current, scaled_sum, output);
  if (0 < i) {
    const double percentage = scaled_sum ? past / scaled_sum : 0;
    *output << " {" << ZuBoxed(percentage).fp<1>() << "%}";
  }
}

static void write_ascii_bucket_value(Count current, double scaled_sum, HistogramText *output)
{
  const double percentage = scaled_sum ? current / scaled_sum : 0;
  *output << " (" << ZuBoxed(current) << " = " << ZuBoxed(percentage).fp<1>() << "%)";
}

double Histogram::get_peak_bucket_size(const SampleSet *sample_set) const
{
  double max_size = 0;
  for (unsigned i = 0; i < HistogramBuckets; i++) {
    const double current_size = get_bucket_size(sample_set->counts[i], i);
    if (current_size > max_size)
      max_size = current_size;
  }
  return max_size;
}

double Histogram::get_bucket_size(const Count current, const unsigned i) const
{
  ZmAssert(m_ranges[i + 1] > m_ranges[i]);
  static const double kTransitionWidth = 5;
  double denominator = m_ranges[i + 1] - m_ranges[i];
  if (denominator > kTransitionWidth)
    denominator = kTransitionWidth;
  return current / denominator;
}

HistogramText Histogram::get_ascii_bucket_range(unsigned i)
{
  HistogramText result;
  result << ZuBoxed(m_ranges[i]);
  return result;
}

} // namespace Zmq::PGMImpl
