{
    // Pure index fixtures. No transport or synthesis.
    Clip probe;
    probe.length=9;
    probe.notes={{4,1,64,.7f},{1,.5,64,.3f},{7,.25,64,.8f}};
    probe.notes[0].mpe=3;
    probe.notes[0].expression={{5000,74,40}};
    const auto original=probe;
    const edit::Selection pick{0,1};
    const auto span=edit::noteExtent(original.notes,pick);
    check(span.start==1. && span.end==5. && span.first==1 && span.last==0,
          "Group handles use chronological edges, independent of event order");
    auto factor=edit::stretchNotes(probe,original.notes,pick,span,64,false);
    check(factor==2. && probe.notes[0].start==7. && probe.notes[0].length==2. &&
          probe.notes[1].length==1. && probe.notes[1].start==1. && probe.notes[2]==original.notes[2] &&
          probe.notes[0].expression==original.notes[0].expression && probe.notes[0].mpe==3,
          "Right group edge clamps all durations and starts together, with MPE intact");
    factor=edit::stretchNotes(probe,original.notes,pick,span,2.,true);
    check(factor==.5 && probe.notes[0].start==4.5 && probe.notes[0].length==.5 &&
          probe.notes[1].start==3. && probe.notes[1].length==.25,
          "Left group edge keeps the rightmost endpoint fixed and reads the initial snapshot");
    factor=edit::stretchNotes(probe,original.notes,pick,span,100,true);
    check(std::abs(factor-.02)<1.e-9 && probe.notes[1].length>=.01 && probe.notes[0].length>probe.notes[1].length,
          "Crossing the opposite edge respects the shortest selected duration");
    edit::stretchNotes(probe,original.notes,pick,span,0.,true);
    check(probe==original && !edit::noteExtent(probe.notes,{0,99}).valid(),
          "Returning a group handle to its origin is bit-exact and stale indices are rejected");
}
