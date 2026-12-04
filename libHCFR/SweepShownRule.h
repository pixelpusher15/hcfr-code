/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2012 Association Homecinema Francophone.  All rights reserved.
/////////////////////////////////////////////////////////////////////////////
//
//  This file is subject to the terms of the GNU General Public License as
//  published by the Free Software Foundation.  A copy of this license is
//  included with this software distribution in the file COPYING.htm. If you
//  do not have a copy, you may obtain a copy by writing to the Free
//  Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
//
//  This software is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details
/////////////////////////////////////////////////////////////////////////////
//  Author(s):
//  PhoenixF15E
/////////////////////////////////////////////////////////////////////////////

// SweepShownRule.h: which measured points of a series the CIE diagram shows
// while a sweep is running. Header only; CMeasure holds a State (Measure.h,
// m_sweepShown), the sweeps in Measure.cpp record into it, the CIE chart asks
// it (CCIEChartGrapher::DrawChart, CCIEChartView::OnUpdate).
//
// The rule. While a sweep runs, a series it has started measuring shows only
// the slots this run has written (a reading that passed; a failed reading
// leaves the previous one in the slot - FailedReadingRule.h - and that one is
// not this run's). A series the sweep has not started, or does not measure,
// shows every slot, as it does outside a sweep. When the sweep is over
// (sweepRunning false) every slot shows again, so the normal render shows
// what the data arrays hold, kept readings included.
//
// The generation changes each time a series starts. The chart keeps a
// retained bitmap during a sweep and adds each new reading to it as a dot; a
// bitmap rendered before the current generation still holds the previous
// run's points of the started series, so the chart renders once in full.

#if !defined(SWEEPSHOWNRULE_H_INCLUDED)
#define SWEEPSHOWNRULE_H_INCLUDED

#include <vector>

namespace SweepShownRule
{
    // The series a sweep can start. The saturation series follow the hue order
    // of CMeasure::SatArray (0 red .. 5 magenta), so SAT_RED + hue names one.
    // CC24 is the active color checker set (m_cc24SatMeasureArray): its sweeps
    // wipe the live array when they start, so the chart needs no slot filter
    // there; it is recorded like the others so the rule holds for it too.
    enum Series
    {
        GRAY = 0,
        SAT_RED,
        SAT_GREEN,
        SAT_BLUE,
        SAT_YELLOW,
        SAT_CYAN,
        SAT_MAGENTA,
        CC24,
        SERIES_COUNT
    };

    // The decision for one slot.
    inline bool IsShown(bool sweepRunning, bool seriesStarted, bool slotWritten)
    {
        return ! sweepRunning || ! seriesStarted || slotWritten;
    }

    class State
    {
    public:
        State() : m_generation(0) { Reset(); }

        // No series started: every slot shows. The generation is left alone,
        // so a later series start still differs from every earlier one.
        void Reset()
        {
            for ( int s = 0; s < SERIES_COUNT; s++ )
            {
                m_started[s] = false;
                m_written[s].clear();
            }
        }

        // A sweep starts measuring 'series': none of its slots is this run's
        // yet. An unknown series is ignored.
        void BeginSeries(int series)
        {
            if ( ! Known ( series ) )
                return;
            m_started[series] = true;
            m_written[series].clear();
            ++m_generation;
        }

        // The sweep wrote a passed reading into 'slot' of 'series'. Ignored for
        // an unknown series, a series not started, or a negative slot.
        void NoteWritten(int series, int slot)
        {
            if ( ! Known ( series ) || ! m_started[series] || slot < 0 )
                return;
            if ( (int) m_written[series].size() <= slot )
                m_written[series].resize ( slot + 1, false );
            m_written[series][slot] = true;
        }

        bool Started(int series) const
        {
            return Known ( series ) && m_started[series];
        }

        bool Written(int series, int slot) const
        {
            return Started ( series ) && slot >= 0 && slot < (int) m_written[series].size()
                && m_written[series][slot];
        }

        // Whether the chart shows slot 'slot' of 'series'; sweepRunning is
        // CMeasure::m_binMeasure.
        bool SlotShown(bool sweepRunning, int series, int slot) const
        {
            return IsShown ( sweepRunning, Started ( series ), Written ( series, slot ) );
        }

        unsigned int Generation() const { return m_generation; }

    private:
        static bool Known(int series) { return series >= 0 && series < SERIES_COUNT; }

        bool m_started[SERIES_COUNT];
        std::vector<bool> m_written[SERIES_COUNT];
        unsigned int m_generation;
    };
}

#endif // !defined(SWEEPSHOWNRULE_H_INCLUDED)
