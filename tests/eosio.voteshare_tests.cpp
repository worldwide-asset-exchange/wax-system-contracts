// The voter reward shares of an account that stops being a proxy while weight is still
// delegated to it, and what becomes of rows that wax-3.4.0 left with a negative rate. The
// damaged states are produced by the code that was live on mainnet, not written by hand.
// wax-3.4.2 repaired such rows on request (repairvoters); that action is gone, and the tests
// that need it run the wax-3.4.2 code that mainnet ran, taken from its deployment proposal.

#include <boost/test/unit_test.hpp>
#include <cmath>
#include <eosio/chain/global_property_object.hpp>

#include "eosio.system_tester.hpp"

using namespace eosio_system;

struct eosio_voteshare_tester : eosio_system_tester {
   using eosio_system_tester::eosio_system_tester;

   const account_name honest    = "producvotera"_n;
   const account_name attacker  = "attacker1111"_n;
   const account_name producer  = "defproducera"_n;
   const account_name producer2 = "defproducerb"_n;
   const account_name repairer  = "repairer1111"_n;   // any account: repairvoters (wax-3.4.2) needs no authority over the rows
   std::vector<account_name> throwaways;

   void upgrade() {
      set_code( config::system_account_name, contracts::system_wasm() );
      set_abi( config::system_account_name, contracts::system_abi().data() );
      load_abi();
      produce_block();
   }
   void load_abi() {
      const auto& accnt = control->db().get<account_object,by_name>( config::system_account_name );
      abi_def abi;
      BOOST_REQUIRE_EQUAL( abi_serializer::to_abi( accnt.abi, abi ), true );
      abi_ser.set_abi( abi, abi_serializer::create_yield_function( abi_serializer_max_time ) );
   }

   // The code, the ABI and the first action of wax-3.4.2 as mainnet got them: the three actions
   // of the proposal code342 in deploy/wax-3.4.2/propose.json (setcode, setabi, pausevclaims(false)).
   void deploy_3_4_2() {
      const fc::variant proposals = fc::json::from_file( contracts::util::wax_3_4_2_proposals() );
      const action propose_code342 = proposals["actions"].get_array()[0].as<action>();
      fc::datastream<const char*> ds( propose_code342.data.data(), propose_code342.data.size() );
      account_name by, proposal_name;
      std::vector<permission_level> requested;
      transaction code342;
      fc::raw::unpack( ds, by );
      fc::raw::unpack( ds, proposal_name );
      fc::raw::unpack( ds, requested );
      fc::raw::unpack( ds, code342 );
      BOOST_REQUIRE_EQUAL( "code342"_n, proposal_name );
      BOOST_REQUIRE_EQUAL( 3u, code342.actions.size() );
      for( const auto& a : code342.actions ) {
         signed_transaction trx;
         trx.actions.push_back( a );
         set_transaction_headers( trx );
         trx.sign( get_private_key( config::system_account_name, "active" ), control->get_chain_id() );
         push_transaction( trx );
      }
      produce_block();
      const auto& eosio = control->db().get<account_metadata_object,by_name>( config::system_account_name );
      BOOST_REQUIRE_EQUAL( "0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952", eosio.code_hash.str() );
      load_abi();
   }

   // eosio.msig as a privileged account with resources of its own: next to the stakes of this
   // suite the default leaves it too little CPU to be deployed.
   void deploy_msig( const std::vector<uint8_t>& wasm, const std::vector<char>& abi ) {
      const asset resources = core_sym::from_string("1000000.0000");
      create_account_with_resources( "eosio.msig"_n, config::system_account_name, core_sym::from_string("5000.0000"), false, resources, resources );
      base_tester::push_action( config::system_account_name, "setpriv"_n, config::system_account_name, mvo()("account", "eosio.msig")("is_priv", 1) );
      set_code( "eosio.msig"_n, wasm );
      set_abi( "eosio.msig"_n, abi.data() );
      produce_block();
   }

   // One producer, an honest voter with 200M staked, an attacker with 50M, ten empty accounts.
   void setup_voters() {
      const asset large_asset = core_sym::from_string("80.0000");
      for( auto a : { producer, producer2, honest, attacker } ) {
         create_account_with_resources( a, config::system_account_name, core_sym::from_string("10.0000"), false, large_asset, large_asset );
      }
      const asset repair_cpu = core_sym::from_string("100000.0000");
      create_account_with_resources( repairer, config::system_account_name, core_sym::from_string("10.0000"), false, large_asset, repair_cpu );
      for( char c = 'a'; c <= 'j'; ++c ) {
         throwaways.emplace_back( std::string("throwaway11") + c );
         create_account_with_resources( throwaways.back(), config::system_account_name, core_sym::from_string("10.0000"), false, large_asset, large_asset );
      }
      BOOST_REQUIRE_EQUAL( success(), regproducer( producer ) );
      produce_block( fc::hours(24) );
      BOOST_REQUIRE_EQUAL( success(), push_action( config::system_account_name, "setminbpvote"_n, mvo()("min", 1) ) );
      transfer( config::system_account_name, honest, core_sym::from_string("200000000.0000"), config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( honest, core_sym::from_string("100000000.0000"), core_sym::from_string("100000000.0000") ) );
      BOOST_REQUIRE_EQUAL( success(), vote( honest, { producer } ) );
      transfer( config::system_account_name, attacker, core_sym::from_string("50000000.0000"), config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( attacker, core_sym::from_string("25000000.0000"), core_sym::from_string("25000000.0000") ) );
      produce_block( fc::hours(24) );
   }

   action_result regproxy( account_name a, bool isproxy ) {
      return push_action( a, "regproxy"_n, mvo()("proxy", a)("isproxy", isproxy) );
   }
   action_result claim( account_name a ) {
      return push_action( a, "voterclaim"_n, mvo()("owner", a) );
   }
   action_result pause( bool paused ) {
      return push_action( config::system_account_name, "pausevclaims"_n, mvo()("paused", paused) );
   }
   // wax-3.4.2 only.
   action_result repair( const std::vector<account_name>& voters ) {
      return push_action( repairer, "repairvoters"_n, mvo()("voters", voters) );
   }
   // What is left without repairvoters: a damaged row is settled when its owner votes or changes
   // its stake. Here each owner votes again.
   template<typename Range>
   void settle_by_voting( const Range& owners ) {
      for( auto x : owners ) {
         BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
      }
   }
   bool claim_switch_row_exists() {
      return !get_row_by_account( config::system_account_name, config::system_account_name, "global.d"_n, "global.d"_n ).empty();
   }

   // The sequence seen on mainnet on 2026-12-23: delegate to x, x unregisters, x votes, move on.
   template<typename Range>
   void cycle_stake_through( const Range& accounts ) {
      for( auto x : accounts ) {
         BOOST_REQUIRE_EQUAL( success(), regproxy( x, true ) );
         BOOST_REQUIRE_EQUAL( success(), vote( attacker, {}, x ) );
         BOOST_REQUIRE_EQUAL( success(), regproxy( x, false ) );
         BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
         produce_block();
      }
   }
   void cycle_stake_through_throwaways() { cycle_stake_through( throwaways ); }

   double rate( account_name a )  { return get_voter_info( a )["unpaid_voteshare_change_rate"].as_double(); }
   double share( account_name a ) { return get_voter_info( a )["unpaid_voteshare"].as_double(); }
   double total_rate()  { return get_global_state()["total_voteshare_change_rate"].as_double(); }
   double total_share() { return get_global_state()["total_unpaid_voteshare"].as_double(); }
   int64_t bucket()     { return get_global_state()["voters_bucket"].as<int64_t>(); }
   fc::time_point total_updated() { return get_global_state()["total_unpaid_voteshare_last_updated"].as<fc::time_point>(); }

   // The share of a row at the time the global total was last settled.
   double share_at_total( account_name a ) {
      const auto v = get_voter_info( a );
      return v["unpaid_voteshare"].as_double() + v["unpaid_voteshare_change_rate"].as_double()
             * double( ( total_updated() - v["unpaid_voteshare_last_updated"].as<fc::time_point>() ).count() / 1E6 );
   }
   // Every account of the test that has a voter row.
   std::vector<account_name> everyone() {
      std::vector<account_name> all;
      for( auto a : throwaways ) {
         if( !get_voter_info( a ).is_null() ) all.push_back( a );
      }
      all.push_back( honest );
      all.push_back( attacker );
      return all;
   }
   // The invariant every reward depends on: the globals are the sums over the voter rows. It
   // holds with damaged rows too (their negative values are part of the sums); once every row
   // is settled no row is negative, which is what the default asks for.
   enum class rows { settled, some_damaged };
   void require_totals_match_rows( rows state = rows::settled ) {
      double rates = 0, shares = 0;
      for( auto a : everyone() ) {
         BOOST_REQUIRE( state == rows::some_damaged || rate( a ) >= 0 );
         BOOST_REQUIRE( state == rows::some_damaged || share( a ) >= 0 );
         rates  += rate( a );
         shares += share_at_total( a );
      }
      BOOST_TEST_REQUIRE( rates == total_rate() );
      BOOST_TEST_REQUIRE( shares == total_share() );
   }
   // A claim pays floor(bucket * own share / total share), computed here from the voter rows.
   void require_fair_claim( account_name claimer, rows state = rows::settled ) {
      const auto now   = control->pending_block_time();
      const auto at    = [&]( account_name a ) {
         const auto v = get_voter_info( a );
         return v["unpaid_voteshare"].as_double() + v["unpaid_voteshare_change_rate"].as_double()
                * double( ( now - v["unpaid_voteshare_last_updated"].as<fc::time_point>() ).count() / 1E6 );
      };
      double total = 0;
      for( auto a : everyone() ) total += at( a );
      const double own     = at( claimer );
      const asset  before  = get_balance( claimer );
      BOOST_REQUIRE_EQUAL( success(), claim( claimer ) );
      const int64_t reward = ( get_balance( claimer ) - before ).get_amount();
      const int64_t full   = bucket() + reward;    // the bucket after its fill, before the payout
      BOOST_REQUIRE( reward > 0 );
      const double exact   = double( full ) * ( own / total );
      BOOST_TEST_REQUIRE( std::abs( double( reward ) - std::floor( exact ) ) <= 1 );    // one unit of rounding
      require_totals_match_rows( state );
      produce_block();
   }
   // Moves to a few seconds before the falling total reaches zero.
   void advance_to_just_before_zero() {
      const double seconds_to_zero = total_share() / -total_rate();
      const auto   target = total_updated() + fc::microseconds( int64_t( ( seconds_to_zero - 5 ) * 1E6 ) );
      produce_block( target - control->head_block_time() );
   }
};

// A chain that has only ever run the code live on mainnet, so global.d does not exist.
struct eosio_voteshare_3_4_0_tester : eosio_voteshare_tester {
   eosio_voteshare_3_4_0_tester() : eosio_voteshare_tester( setup_level::core_token ) {
      set_code( config::system_account_name, contracts::util::system_wasm_deployed_3_4_0() );
      set_abi( config::system_account_name, contracts::util::system_abi_deployed_3_4_0().data() );
      load_abi();
      base_tester::push_action( config::system_account_name, "init"_n, config::system_account_name, mvo()("version", 0)("core", CORE_SYM_STR) );
      remaining_setup();
      setup_voters();
   }
};

BOOST_AUTO_TEST_SUITE(eosio_voteshare_tests)

// The attack against the code that was live: a fifth of the honest stake takes the whole bucket.
BOOST_FIXTURE_TEST_CASE( deployed_3_4_0_lets_one_claim_take_the_bucket, eosio_voteshare_3_4_0_tester ) try {
   cycle_stake_through_throwaways();
   BOOST_REQUIRE( rate( throwaways[0] ) < 0 );
   BOOST_REQUIRE( total_rate() < 0 );

   advance_to_just_before_zero();
   const asset before = get_balance( attacker );
   BOOST_REQUIRE_EQUAL( success(), claim( attacker ) );
   BOOST_REQUIRE_EQUAL( 0, bucket() );
   BOOST_REQUIRE( get_balance( attacker ) > before );
   BOOST_REQUIRE_EQUAL( 0, get_balance( "eosio.voters"_n ).get_amount() );
} FC_LOG_AND_RETHROW()

// The same sequence against this source leaves no negative rate and the invariant holds.
BOOST_FIXTURE_TEST_CASE( unregistered_proxy_keeps_only_its_own_weight, eosio_voteshare_tester, * boost::unit_test::tolerance(1e-10) ) try {
   setup_voters();
   cycle_stake_through_throwaways();
   for( auto x : throwaways ) {
      BOOST_REQUIRE_EQUAL( 0.0, rate( x ) );
   }
   require_totals_match_rows();

   // With stake of its own, the account earns on exactly that stake, whether or not it is a proxy
   // and however much is delegated to it.
   const auto x = throwaways.back();
   const auto own = core_sym::from_string("0.0003");
   transfer( config::system_account_name, x, own, config::system_account_name );
   BOOST_REQUIRE_EQUAL( success(), stake( x, own, core_sym::from_string("0.0000") ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   BOOST_REQUIRE_EQUAL( success(), regproxy( x, true ) );
   BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   require_totals_match_rows();
   require_fair_claim( honest );
   require_fair_claim( attacker );
} FC_LOG_AND_RETHROW()

// A chain that never had the wax-3.4.2 repair, upgraded at the worst moment. It has no global.d
// row, so claims are paused, and that is the protection: nothing repairs rows on request here,
// only their owner settles them, by voting again. The rest of the test is what happens when
// claims are resumed anyway. The contract refuses them while the total rate is negative, and
// after that any share larger than the total. A smaller share is paid from the short total, and
// paid too much: such a chain has to take wax-3.4.2 and its repair first, as mainnet did.
BOOST_FIXTURE_TEST_CASE( unrepaired_chain_stays_paused_and_why, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   advance_to_just_before_zero();
   upgrade();
   BOOST_REQUIRE( !claim_switch_row_exists() );
   const auto paused = wasm_assert_msg( "voter claims are paused" );
   BOOST_REQUIRE_EQUAL( paused, claim( attacker ) );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );
   BOOST_REQUIRE_EQUAL( paused, push_action( attacker, "claimgbmvote"_n, mvo()("owner", attacker) ) );
   settle_by_voting( std::vector<account_name>( throwaways.begin(), throwaways.begin() + 1 ) );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );    // settling rows does not resume claims
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );

   const int64_t pool = get_balance( "eosio.voters"_n ).get_amount();
   const auto negative_rate = wasm_assert_msg( "voter claims are paused: the total vote share rate is negative" );
   BOOST_REQUIRE( total_rate() < 0 );
   BOOST_REQUIRE_EQUAL( negative_rate, claim( attacker ) );
   BOOST_REQUIRE_EQUAL( negative_rate, claim( honest ) );
   BOOST_REQUIRE_EQUAL( negative_rate, push_action( attacker, "claimgbmvote"_n, mvo()("owner", attacker) ) );
   require_totals_match_rows( rows::some_damaged );

   // Four of ten: the rate is still negative.
   settle_by_voting( std::vector<account_name>( throwaways.begin() + 1, throwaways.begin() + 4 ) );
   BOOST_REQUIRE( total_rate() < 0 );
   BOOST_REQUIRE_EQUAL( negative_rate, claim( honest ) );

   // Seven of ten: the rate is positive, the total is still smaller than the honest voter's share.
   settle_by_voting( std::vector<account_name>( throwaways.begin() + 4, throwaways.begin() + 7 ) );
   BOOST_REQUIRE( total_rate() > 0 );
   BOOST_REQUIRE( total_share() > 0 );
   BOOST_REQUIRE( total_share() < share_at_total( honest ) );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "vote share exceeds the total vote share" ), claim( honest ) );
   BOOST_REQUIRE_EQUAL( pool, get_balance( "eosio.voters"_n ).get_amount() );

   // The smaller share is paid, and paid too much: its part of the short total, not of the sum
   // of the shares. This is what remains open until the last damaged row is settled.
   const double  own      = share_at_total( attacker );
   const double  of_short = own / total_share();
   const double  of_sum   = own / ( own + share_at_total( honest ) );
   BOOST_REQUIRE( of_short > 1.2 * of_sum );
   const asset   before   = get_balance( attacker );
   BOOST_REQUIRE_EQUAL( success(), claim( attacker ) );
   const int64_t reward   = ( get_balance( attacker ) - before ).get_amount();
   const double  full     = double( bucket() + reward );
   BOOST_REQUIRE( reward > 1.2 * of_sum * full );
   BOOST_REQUIRE( reward < full );

   settle_by_voting( std::vector<account_name>( throwaways.begin() + 7, throwaways.end() ) );
   require_totals_match_rows();
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// The total has already passed zero when the upgrade lands: claims were failing, nothing is lost.
BOOST_FIXTURE_TEST_CASE( rows_settle_after_the_total_went_negative, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   advance_to_just_before_zero();
   produce_block( fc::hours(6) );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "no rewards available." ), claim( honest ) );
   upgrade();
   settle_by_voting( throwaways );
   require_totals_match_rows();
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   require_fair_claim( honest );
   require_fair_claim( attacker );
} FC_LOG_AND_RETHROW()

// Damaged rows change before they are settled: by voting again under the old code, or by
// registering as a proxy again. Each ends with a share earned before the damage intact.
BOOST_FIXTURE_TEST_CASE( damaged_rows_that_changed_before_they_settled, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   const auto x = throwaways[0], y = throwaways[1], z = throwaways[2], w = throwaways[3];
   const auto own = core_sym::from_string("1000.0000");
   for( auto a : { x, w } ) {
      transfer( config::system_account_name, a, own, config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( a, core_sym::from_string("500.0000"), core_sym::from_string("500.0000") ) );
      BOOST_REQUIRE_EQUAL( success(), vote( a, { producer } ) );
   }
   produce_block( fc::hours(24) );
   cycle_stake_through_throwaways();
   const double earned = share( x );
   BOOST_REQUIRE( earned > 0 );
   BOOST_REQUIRE( rate( x ) < 0 );
   produce_block( fc::hours(200) );

   // Voting again under the old code books the loss into the row: a negative share with a rate
   // that is zero (y, no stake) or positive (w, own stake). The global rate shows neither.
   BOOST_REQUIRE_EQUAL( success(), vote( y, { producer } ) );
   BOOST_REQUIRE( share( y ) < 0 );
   BOOST_REQUIRE_EQUAL( 0.0, rate( y ) );
   BOOST_REQUIRE_EQUAL( success(), vote( w, { producer } ) );
   BOOST_REQUIRE( share( w ) < 0 );
   BOOST_REQUIRE( rate( w ) > 0 );
   BOOST_REQUIRE_EQUAL( success(), regproxy( z, true ) );
   BOOST_REQUIRE( rate( z ) < 0 );
   const double w_rate    = rate( w );
   const auto   w_updated = get_voter_info( w )["unpaid_voteshare_last_updated"].as<fc::time_point>();
   produce_block( fc::hours(1) );

   upgrade();
   BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
   BOOST_TEST_REQUIRE( earned == share( x ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   require_totals_match_rows( rows::some_damaged );

   settle_by_voting( std::vector<account_name>( throwaways.begin() + 1, throwaways.end() ) );
   BOOST_REQUIRE_EQUAL( 0.0, share( y ) );
   BOOST_REQUIRE_EQUAL( 0.0, rate( z ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( w ) );
   // What w earned at its positive rate since it voted again is kept, only the loss is gone.
   const auto w_elapsed = get_voter_info( w )["unpaid_voteshare_last_updated"].as<fc::time_point>() - w_updated;
   BOOST_TEST_REQUIRE( w_rate * double( w_elapsed.count() / 1E6 ) == share( w ) );
   require_totals_match_rows();
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   require_fair_claim( x );
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// A damaged row claims before it is settled, on a chain where claims were resumed with damaged
// rows left. While what it earned still outweighs what its negative rate has taken, it is paid
// that remainder; afterwards the claim is refused. Neither changes the rate: only a vote or a
// stake change of the owner settles the row.
BOOST_FIXTURE_TEST_CASE( damaged_row_claims_before_it_settles, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   const auto x = throwaways[0], y = throwaways[1];
   const auto own = core_sym::from_string("1000000.0000");
   transfer( config::system_account_name, x, own, config::system_account_name );
   BOOST_REQUIRE_EQUAL( success(), stake( x, core_sym::from_string("500000.0000"), core_sym::from_string("500000.0000") ) );
   BOOST_REQUIRE_EQUAL( success(), vote( x, { producer } ) );
   produce_block( fc::hours(24) );
   // Two damaged rows leave the total rate positive, so the claims below reach the share itself.
   cycle_stake_through( std::vector<account_name>{ x, y } );
   const double earned = share( x );
   BOOST_REQUIRE( rate( x ) < 0 );
   BOOST_REQUIRE( rate( y ) < 0 );
   upgrade();
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   BOOST_REQUIRE( total_rate() > 0 );
   require_totals_match_rows( rows::some_damaged );

   // x: a few seconds of the negative rate against a day of earnings.
   BOOST_REQUIRE( share_at_total( x ) > 0 );
   BOOST_REQUIRE( share_at_total( x ) < earned );
   const double x_rate = rate( x );
   require_fair_claim( x, rows::some_damaged );
   BOOST_REQUIRE_EQUAL( 0.0, share( x ) );
   BOOST_REQUIRE_EQUAL( x_rate, rate( x ) );

   // y never earned anything: its share is negative, the claim is refused and the row is as it was.
   const auto y_row = get_voter_info( y );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "no rewards available." ), claim( y ) );
   REQUIRE_MATCHING_OBJECT( y_row, get_voter_info( y ) );

   // A day later x is where y is.
   produce_block( fc::hours(25) );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "no rewards available." ), claim( x ) );
   BOOST_REQUIRE_EQUAL( x_rate, rate( x ) );
   require_totals_match_rows( rows::some_damaged );

   settle_by_voting( std::vector<account_name>{ x, y } );
   BOOST_REQUIRE_EQUAL( 0.0, share( x ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   BOOST_REQUIRE_EQUAL( 0.0, rate( y ) );
   require_totals_match_rows();
   produce_block( fc::hours(1) );
   require_fair_claim( x );
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// delegatebw and undelegatebw of a damaged row's owner settle the row, as a vote does: the share
// earned before the damage is kept and the rate becomes the weight of the new stake.
BOOST_FIXTURE_TEST_CASE( stake_changes_settle_a_damaged_row, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   const auto x = throwaways[0], w = throwaways[1];
   const auto half = core_sym::from_string("500.0000");
   for( auto a : { x, w } ) {
      transfer( config::system_account_name, a, core_sym::from_string("2000.0000"), config::system_account_name );
      BOOST_REQUIRE_EQUAL( success(), stake( a, half, half ) );
      BOOST_REQUIRE_EQUAL( success(), vote( a, { producer } ) );
   }
   produce_block( fc::hours(24) );
   cycle_stake_through( std::vector<account_name>{ x, w } );
   const double x_earned = share( x ), w_earned = share( w );
   BOOST_REQUIRE( x_earned > 0 && w_earned > 0 );
   BOOST_REQUIRE( rate( x ) < 0 );
   BOOST_REQUIRE( rate( w ) < 0 );
   produce_block( fc::hours(100) );
   upgrade();

   BOOST_REQUIRE_EQUAL( success(), stake( x, half, half ) );
   BOOST_TEST_REQUIRE( x_earned == share( x ) );
   BOOST_REQUIRE_EQUAL( stake2votes( core_sym::from_string("2000.0000") ), rate( x ) );
   require_totals_match_rows( rows::some_damaged );

   BOOST_REQUIRE_EQUAL( success(), unstake( w, core_sym::from_string("100.0000"), core_sym::from_string("100.0000") ) );
   BOOST_TEST_REQUIRE( w_earned == share( w ) );
   BOOST_REQUIRE_EQUAL( stake2votes( core_sym::from_string("800.0000") ), rate( w ) );
   require_totals_match_rows();

   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   require_fair_claim( x );
   require_fair_claim( w );
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// The path mainnet takes to this code: damaged under wax-3.4.0, upgraded to wax-3.4.2 and repaired
// there, then upgraded to this source. The claim switch keeps the state the wax-3.4.2 deployment
// wrote (not paused), the totals stay the sums over the rows, and repairvoters is gone.
BOOST_FIXTURE_TEST_CASE( upgrade_from_a_repaired_3_4_2, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   produce_block( fc::hours(24) );
   deploy_3_4_2();
   BOOST_REQUIRE_EQUAL( success(), repair( throwaways ) );
   require_totals_match_rows();
   require_fair_claim( attacker );
   produce_block( fc::hours(12) );

   const auto before = get_global_state();
   upgrade();
   BOOST_REQUIRE( abi_ser.get_action_type( "repairvoters"_n ).empty() );
   BOOST_REQUIRE( !abi_ser.get_action_type( "pausevclaims"_n ).empty() );
   const auto claim_state = get_row_by_account( config::system_account_name, config::system_account_name, "global.d"_n, "global.d"_n );
   BOOST_REQUIRE_EQUAL( 1u, claim_state.size() );
   BOOST_REQUIRE_EQUAL( 0, claim_state[0] );
   BOOST_REQUIRE_EQUAL( before["total_unpaid_voteshare"].as_double(), total_share() );
   BOOST_REQUIRE_EQUAL( before["total_voteshare_change_rate"].as_double(), total_rate() );
   require_totals_match_rows();
   require_fair_claim( honest );
   produce_block( fc::hours(13) );
   require_fair_claim( attacker );
} FC_LOG_AND_RETHROW()

// The same path with claims paused under wax-3.4.2: the upgrade does not resume them.
BOOST_FIXTURE_TEST_CASE( upgrade_keeps_a_pause_set_under_3_4_2, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   cycle_stake_through_throwaways();
   produce_block( fc::hours(24) );
   deploy_3_4_2();
   BOOST_REQUIRE_EQUAL( success(), repair( throwaways ) );
   BOOST_REQUIRE_EQUAL( success(), pause( true ) );
   const auto paused = wasm_assert_msg( "voter claims are paused" );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );

   upgrade();
   const auto claim_state = get_row_by_account( config::system_account_name, config::system_account_name, "global.d"_n, "global.d"_n );
   BOOST_REQUIRE_EQUAL( 1u, claim_state.size() );
   BOOST_REQUIRE_EQUAL( 1, claim_state[0] );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );
   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

// The claim switch. A chain initialised with this code has the global.d row from init, not
// paused, and pays claims without any pausevclaims call; eosio can pause and resume them; shares
// keep accruing meanwhile.
BOOST_FIXTURE_TEST_CASE( pausevclaims_pauses_and_resumes, eosio_voteshare_tester, * boost::unit_test::tolerance(1e-10) ) try {
   setup_voters();
   BOOST_REQUIRE_EQUAL( success(), vote( attacker, { producer } ) );
   produce_block( fc::hours(24) );
   const auto claim_state = get_row_by_account( config::system_account_name, config::system_account_name, "global.d"_n, "global.d"_n );
   BOOST_REQUIRE_EQUAL( 1u, claim_state.size() );
   BOOST_REQUIRE_EQUAL( 0, claim_state[0] );
   require_fair_claim( honest );

   BOOST_REQUIRE_EQUAL( error( "missing authority of eosio" ), push_action( attacker, "pausevclaims"_n, mvo()("paused", true) ) );
   BOOST_REQUIRE_EQUAL( success(), pause( true ) );
   const auto paused = wasm_assert_msg( "voter claims are paused" );
   BOOST_REQUIRE_EQUAL( paused, claim( attacker ) );
   BOOST_REQUIRE_EQUAL( paused, push_action( attacker, "claimgbmvote"_n, mvo()("owner", attacker) ) );
   const double at_pause = share_at_total( attacker );
   produce_block( fc::hours(25) );
   BOOST_REQUIRE_EQUAL( paused, claim( honest ) );
   BOOST_REQUIRE_EQUAL( error( "missing authority of eosio" ), push_action( attacker, "pausevclaims"_n, mvo()("paused", false) ) );

   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   const asset before = get_balance( attacker );
   require_fair_claim( attacker );
   require_fair_claim( honest );
   // The attacker's claim covers the paused day as well.
   BOOST_REQUIRE( at_pause > 0 );
   BOOST_REQUIRE( get_balance( attacker ) > before );
} FC_LOG_AND_RETHROW()

// min_bps_voting_reward above 1 (5 on mainnet): a voter earns on its own stake only while it
// votes for at least that many producers or uses a proxy. The minimum is read when the row is
// next updated. Below the minimum the rate is zero, also for the accounts of the sequence that
// used to leave a negative rate.
BOOST_FIXTURE_TEST_CASE( minimum_producers_above_one, eosio_voteshare_tester, * boost::unit_test::tolerance(1e-10) ) try {
   setup_voters();
   BOOST_REQUIRE_EQUAL( success(), regproducer( producer2 ) );
   const double with_one = rate( honest );
   BOOST_REQUIRE( with_one > 0 );

   BOOST_REQUIRE_EQUAL( success(), push_action( config::system_account_name, "setminbpvote"_n, mvo()("min", 2) ) );
   BOOST_REQUIRE_EQUAL( with_one, rate( honest ) );    // not touched yet
   BOOST_REQUIRE_EQUAL( success(), vote( honest, { producer } ) );
   BOOST_REQUIRE_EQUAL( 0.0, rate( honest ) );
   BOOST_REQUIRE_EQUAL( success(), vote( attacker, { producer } ) );
   BOOST_REQUIRE_EQUAL( 0.0, rate( attacker ) );
   require_totals_match_rows();
   produce_block();
   BOOST_REQUIRE_EQUAL( success(), vote( honest, { producer, producer2 } ) );
   BOOST_REQUIRE_EQUAL( stake2votes( core_sym::from_string("200000000.0000") ), rate( honest ) );
   require_totals_match_rows();

   // Through a proxy the voter earns whatever the proxy votes for; the proxy earns on its own
   // stake (none here) and only with enough producers.
   cycle_stake_through_throwaways();
   for( auto x : throwaways ) {
      BOOST_REQUIRE_EQUAL( 0.0, rate( x ) );
   }
   BOOST_REQUIRE_EQUAL( stake2votes( core_sym::from_string("50000000.0000") ), rate( attacker ) );
   require_totals_match_rows();

   const auto x = throwaways.back();
   const auto own = core_sym::from_string("0.0003");
   transfer( config::system_account_name, x, own, config::system_account_name );
   BOOST_REQUIRE_EQUAL( success(), stake( x, own, core_sym::from_string("0.0000") ) );
   BOOST_REQUIRE_EQUAL( 0.0, rate( x ) );                  // one producer
   BOOST_REQUIRE_EQUAL( success(), vote( x, { producer, producer2 } ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );
   BOOST_REQUIRE_EQUAL( success(), regproxy( x, true ) );
   BOOST_REQUIRE_EQUAL( success(), vote( attacker, {}, x ) );
   BOOST_REQUIRE_EQUAL( stake2votes( own ), rate( x ) );   // the delegated weight is not the proxy's
   require_totals_match_rows();

   produce_block( fc::hours(24) );
   require_fair_claim( honest );
   require_fair_claim( attacker );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "no rewards available." ), claim( throwaways[0] ) );
} FC_LOG_AND_RETHROW()

// A claim that is refused fails the transaction that carries it. Here the claim is an inline
// action of eosio.msig::exec: the exec fails with the refusal, nothing is paid, the proposal
// stays, and the same exec goes through once claims are resumed.
BOOST_FIXTURE_TEST_CASE( refused_claim_fails_the_transaction_that_carries_it, eosio_voteshare_tester, * boost::unit_test::tolerance(1e-10) ) try {
   setup_voters();
   deploy_msig( contracts::msig_wasm(), contracts::msig_abi() );
   BOOST_REQUIRE_EQUAL( success(), buyrambytes( config::system_account_name, honest, 100000 ) );
   produce_block( fc::hours(24) );

   transaction claim_trx;
   claim_trx.actions.push_back( get_action( config::system_account_name, "voterclaim"_n, { { honest, config::active_name } }, mvo()("owner", honest) ) );
   claim_trx.expiration = fc::time_point_sec( control->head_block_time() + fc::days(30) );
   const auto msig = [&]( action_name act, const variant_object& data ) {
      base_tester::push_action( "eosio.msig"_n, act, honest, data );
      produce_block();
   };
   msig( "propose"_n, mvo()("proposer", honest)("proposal_name", "claim")("requested", std::vector<permission_level>{ { honest, config::active_name } })("trx", claim_trx) );
   msig( "approve"_n, mvo()("proposer", honest)("proposal_name", "claim")("level", permission_level{ honest, config::active_name }) );
   const auto exec = [&] { msig( "exec"_n, mvo()("proposer", honest)("proposal_name", "claim")("executer", honest) ); };

   BOOST_REQUIRE_EQUAL( success(), pause( true ) );
   const asset before = get_balance( honest );
   const int64_t pool = get_balance( "eosio.voters"_n ).get_amount();
   BOOST_REQUIRE_EXCEPTION( exec(), eosio_assert_message_exception, eosio_assert_message_is( "voter claims are paused" ) );
   BOOST_REQUIRE_EQUAL( before, get_balance( honest ) );
   BOOST_REQUIRE_EQUAL( pool, get_balance( "eosio.voters"_n ).get_amount() );
   BOOST_REQUIRE( !get_row_by_account( "eosio.msig"_n, honest, "proposal"_n, "claim"_n ).empty() );

   BOOST_REQUIRE_EQUAL( success(), pause( false ) );
   exec();
   BOOST_REQUIRE( get_balance( honest ) > before );
   BOOST_REQUIRE( get_row_by_account( "eosio.msig"_n, honest, "proposal"_n, "claim"_n ).empty() );
   require_totals_match_rows();
} FC_LOG_AND_RETHROW()

// Voters that were never damaged: the same history on the live code and on this source gives the
// same rows, the same totals and the same payout, bit for bit.
BOOST_AUTO_TEST_CASE( undamaged_voters_are_bit_identical_to_3_4_0 ) try {
   eosio_voteshare_3_4_0_tester live, fixed;
   fixed.upgrade();
   BOOST_REQUIRE_EQUAL( live.success(), fixed.pause( false ) );
   while( live.control->head_block_time() < fixed.control->head_block_time() ) live.produce_block();

   const auto proxy = live.throwaways[0];
   auto same = [&]() {
      BOOST_REQUIRE( live.control->head_block_time() == fixed.control->head_block_time() );
      for( auto a : { live.honest, live.attacker, proxy } ) {
         BOOST_REQUIRE_EQUAL( live.get_voter_info( a ).is_null(), fixed.get_voter_info( a ).is_null() );
         if( live.get_voter_info( a ).is_null() ) continue;    // the proxy, until it registers
         BOOST_REQUIRE_EQUAL( live.rate( a ),  fixed.rate( a ) );
         BOOST_REQUIRE_EQUAL( live.share( a ), fixed.share( a ) );
      }
      BOOST_REQUIRE_EQUAL( live.total_rate(),  fixed.total_rate() );
      BOOST_REQUIRE_EQUAL( live.total_share(), fixed.total_share() );
      BOOST_REQUIRE_EQUAL( live.bucket(),      fixed.bucket() );
   };
   auto both = [&]( auto&& step ) {
      BOOST_REQUIRE_EQUAL( live.success(), step( live ) );
      BOOST_REQUIRE_EQUAL( live.success(), step( fixed ) );
      live.produce_block( fc::hours(30) );
      fixed.produce_block( fc::hours(30) );
      same();
   };
   using T = eosio_voteshare_tester;
   both( []( T& t ) { return t.vote( t.attacker, { t.producer } ); } );
   both( [&]( T& t ) { return t.regproxy( proxy, true ); } );
   both( [&]( T& t ) { return t.vote( proxy, { t.producer } ); } );
   both( [&]( T& t ) { return t.vote( t.attacker, {}, proxy ); } );
   both( []( T& t ) { return t.unstake( t.honest, core_sym::from_string("1234.5678"), core_sym::from_string("0.0001") ); } );
   both( []( T& t ) { return t.claim( t.honest ); } );
   both( []( T& t ) { return t.claim( t.attacker ); } );
   both( []( T& t ) { return t.vote( t.attacker, { t.producer } ); } );
   both( []( T& t ) { return t.vote( t.honest, {} ); } );
   both( []( T& t ) { return t.claim( t.honest ); } );
   BOOST_REQUIRE_EQUAL( live.get_balance( live.honest ), fixed.get_balance( fixed.honest ) );
   BOOST_REQUIRE_EQUAL( live.get_balance( live.attacker ), fixed.get_balance( fixed.attacker ) );
} FC_LOG_AND_RETHROW()

// deploy/wax-3.4.2/propose.json, byte for byte, on a chain set up like mainnet: wax-3.4.0 as
// eosio, the eosio.msig build live since 2026-11-11, mainnet's chain parameters (inline actions
// limited to 300000 bytes, less than the WASM), eosio@active held by two of three admin accounts.
BOOST_FIXTURE_TEST_CASE( mainnet_proposals_deploy_the_upgrade, eosio_voteshare_3_4_0_tester, * boost::unit_test::tolerance(1e-10) ) try {
   const account_name proposer = "4tioi.waa"_n;
   const std::vector<account_name> admins = { "admin1.wax"_n, "admin2.wax"_n, "admin3.wax"_n };
   const std::string deployed = "0f6cc4d64ec635833352efe3440817760038d2cfb93aedf14361c1eefff03952";

   cycle_stake_through_throwaways();
   produce_block( fc::hours(24) );

   deploy_msig( contracts::util::msig_wasm_deployed_2026(), contracts::util::msig_abi_deployed() );
   const asset resources = core_sym::from_string("1000000.0000");
   for( auto a : admins ) {
      create_account_with_resources( a, config::system_account_name, core_sym::from_string("10.0000"), false, resources, resources );
   }
   create_account_with_resources( proposer, config::system_account_name, core_sym::from_string("10.0000"), false, resources, resources );
   BOOST_REQUIRE_EQUAL( success(), buyrambytes( config::system_account_name, proposer, 600000 ) );
   produce_block();

   signed_transaction propose;
   const fc::variant proposals = fc::json::from_file( contracts::util::wax_3_4_2_proposals() );
   for( const auto& a : proposals["actions"].get_array() ) {
      propose.actions.push_back( a.as<action>() );
   }
   BOOST_REQUIRE_EQUAL( 2u, propose.actions.size() );

   // The last action of wax342 sets the parameters that are live on mainnet: start from them.
   transaction wax342;
   {
      const auto& data = propose.actions[1].data;
      fc::datastream<const char*> ds( data.data(), data.size() );
      account_name by, proposal_name;
      std::vector<permission_level> requested;
      fc::raw::unpack( ds, by );
      fc::raw::unpack( ds, proposal_name );
      fc::raw::unpack( ds, requested );
      fc::raw::unpack( ds, wax342 );
      BOOST_REQUIRE_EQUAL( 0u, ds.remaining() );
      BOOST_REQUIRE_EQUAL( proposer, by );
      BOOST_REQUIRE_EQUAL( "wax342"_n, proposal_name );
      BOOST_REQUIRE_EQUAL( 3u, requested.size() );
   }
   {
      signed_transaction trx;
      trx.actions.push_back( wax342.actions.back() );
      set_transaction_headers( trx );
      trx.sign( get_private_key( config::system_account_name, "active" ), control->get_chain_id() );
      push_transaction( trx );
      produce_block();
   }
   const auto inline_limit = [&] { return control->get_global_properties().configuration.max_inline_action_size; };
   BOOST_REQUIRE_EQUAL( 300000u, inline_limit() );
   BOOST_REQUIRE( contracts::system_wasm().size() > inline_limit() );

   // From here nothing is signed for eosio: its active permission is two of the three admins.
   set_authority( config::system_account_name, config::active_name,
                  authority( 2, {}, { { { admins[0], config::active_name }, 1 }, { { admins[1], config::active_name }, 1 }, { { admins[2], config::active_name }, 1 } } ),
                  config::owner_name, { { config::system_account_name, config::active_name } }, { get_private_key( config::system_account_name, "active" ) } );
   produce_block();

   const auto code_hash = [&] { return control->db().get<account_metadata_object,by_name>( config::system_account_name ).code_hash.str(); };
   const std::string live = code_hash();
   BOOST_REQUIRE( live != deployed );

   set_transaction_headers( propose );
   propose.sign( get_private_key( proposer, "active" ), control->get_chain_id() );
   push_transaction( propose );
   produce_block();

   const auto msig = [&]( account_name actor, action_name act, const variant_object& data ) {
      base_tester::push_action( "eosio.msig"_n, act, actor, data );
      produce_block();
   };
   const auto exec = [&] { msig( proposer, "exec"_n, mvo()("proposer", proposer)("proposal_name", "wax342")("executer", proposer) ); };

   // One approval is not enough, and a failed exec changes nothing.
   msig( admins[1], "approve"_n, mvo()("proposer", proposer)("proposal_name", "wax342")("level", permission_level{ admins[1], config::active_name }) );
   BOOST_REQUIRE_EXCEPTION( exec(), eosio_assert_message_exception, eosio_assert_message_is( "transaction authorization failed" ) );
   BOOST_REQUIRE_EQUAL( live, code_hash() );
   BOOST_REQUIRE_EQUAL( 300000u, inline_limit() );

   msig( admins[2], "approve"_n, mvo()("proposer", proposer)("proposal_name", "wax342")("level", permission_level{ admins[2], config::active_name }) );
   exec();

   BOOST_REQUIRE_EQUAL( deployed, code_hash() );
   BOOST_REQUIRE_EQUAL( 300000u, inline_limit() );
   BOOST_REQUIRE( get_row_by_account( "eosio.msig"_n, proposer, "proposal"_n, "code342"_n ).empty() );
   BOOST_REQUIRE( get_row_by_account( "eosio.msig"_n, proposer, "proposal"_n, "wax342"_n ).empty() );
   const auto claim_state = get_row_by_account( config::system_account_name, config::system_account_name, "global.d"_n, "global.d"_n );
   BOOST_REQUIRE_EQUAL( 1u, claim_state.size() );
   BOOST_REQUIRE_EQUAL( 0, claim_state[0] );    // pausevclaims(false) ran in the new code

   // The deployed code is wax-3.4.2: it refuses claims until the rows are repaired, and it is the
   // code that has repairvoters.
   load_abi();
   BOOST_REQUIRE( total_rate() < 0 );
   BOOST_REQUIRE_EQUAL( wasm_assert_msg( "voter claims are paused: the total vote share rate is negative" ), claim( honest ) );
   BOOST_REQUIRE_EQUAL( success(), repair( throwaways ) );
   require_totals_match_rows();
   require_fair_claim( honest );
} FC_LOG_AND_RETHROW()

BOOST_AUTO_TEST_SUITE_END()
