#include "../src/PresenceQuestExplorationPolicy.h"
#include <cstdlib>
#include <iostream>

namespace
{
unsigned checks = 0;
void Check(bool condition, char const* message)
{
    ++checks;
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(1);
    }
}
}

int main()
{
    using namespace Presence;
    QuestAreaTriggerFacts facts{true, true, true, true, true, true, false};
    Check(QuestAreaTriggerEligible(facts), "owned ready actor has an outstanding linked investigation");
    for (unsigned gate = 0; gate < 6; ++gate)
    {
        QuestAreaTriggerFacts unavailable = facts;
        switch (gate)
        {
            case 0: unavailable.ownedReady = false; break;
            case 1: unavailable.triggerKnown = false; break;
            case 2: unavailable.linkedQuestKnown = false; break;
            case 3: unavailable.questStatusKnown = false; break;
            case 4: unavailable.questIncomplete = false; break;
            case 5: unavailable.explorationRequired = false; break;
        }
        Check(!QuestAreaTriggerEligible(unavailable), "missing readiness/trigger/held state cannot notify");
    }
    facts.explorationRecorded = true;
    Check(!QuestAreaTriggerEligible(facts), "already recorded investigation never sends another notification");
    Check(!QuestAreaTriggerEligible({}), "unknown facts are not evidence of eligibility");

    QuestAreaTriggerEpisodes episodes;
    Check(episodes.BeginSample(1000, 530, 0), "first observation is sampled");
    Check(!episodes.BeginSample(1499, 530, 0), "heartbeat noise is bounded to 500ms");
    Check(episodes.BeginSample(1500, 530, 0), "next sampling boundary is inclusive");
    Check(!episodes.Observe(4000, 9000, true, false), "outside geometry cannot notify");
    Check(episodes.Observe(4000, 9000, true, true), "normal entry can notify");
    Check(!episodes.Observe(4000, 9000, true, true), "stationary actor cannot spam handler");
    Check(episodes.BeginSample(2000, 530, 0), "later sample still runs");
    Check(!episodes.Observe(4000, 9000, true, true), "elapsed time does not authorize blind event retry");
    Check(!episodes.Observe(4000, 9000, true, false), "exit itself does not grant anything");
    Check(episodes.Observe(4000, 9000, true, true), "physical re-entry rearms normal notification");
    Check(!episodes.Observe(4000, 9000, false, true), "death/in-flight/teleport/unowned gate blocks notification");
    Check(episodes.Observe(4000, 9000, true, true), "new valid held quest context may be observed afresh");
    Check(!episodes.Observe(0, 9000, true, true), "zero trigger cannot be emitted");
    Check(!episodes.Observe(4001, 0, true, true), "zero linked quest cannot be emitted");
    Check(episodes.BeginSample(2001, 1, 0), "map change clears old map episode and sampling timer");
    Check(episodes.Observe(4000, 9000, true, true), "new map has an independent entry episode");
    Check(episodes.BeginSample(2002, 1, 42), "instance change clears old instance episode");
    Check(episodes.Observe(4000, 9000, true, true), "new instance has an independent entry episode");
    Check(episodes.Observe(4000, 9001, true, true), "live relation replacement does not inherit old quest episode");
    episodes.Retain({});
    Check(episodes.Observe(4000, 9001, true, true), "removed and restored ObjectMgr relation is observed afresh");
    episodes.Reset();
    Check(episodes.BeginSample(0, 530, 0), "death/disconnect reset discards old cadence");
    Check(episodes.Observe(4000, 9001, true, true), "ordinary fresh world presence is rechecked");
    episodes.Reset();
    auto maximum = std::numeric_limits<std::uint64_t>::max();
    Check(episodes.BeginSample(maximum - 1, 530, 0), "late monotonic timestamp is supported");
    Check(!episodes.BeginSample(maximum - 1, 530, 0), "cadence arithmetic never wraps into an immediate retry");
    // No helper mutates a quest, completes it, grants items or bypasses core geometry.
    std::cout << checks << " quest exploration policy checks passed\n";
}
